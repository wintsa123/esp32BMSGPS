package com.fuckingbms.cast

import android.app.Notification
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.Service
import android.content.Context
import android.content.Intent
import android.graphics.Bitmap
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import android.graphics.PixelFormat
import android.graphics.Point
import android.graphics.Rect
import android.hardware.display.DisplayManager
import android.hardware.display.VirtualDisplay
import android.media.Image
import android.media.ImageReader
import android.media.projection.MediaProjection
import android.media.projection.MediaProjectionManager
import android.os.Build
import android.os.Handler
import android.os.HandlerThread
import android.os.IBinder
import android.os.Looper
import android.os.SystemClock
import android.util.Base64
import android.util.Log
import android.view.Display
import android.view.WindowInsets
import android.view.WindowManager
import java.io.BufferedInputStream
import java.io.ByteArrayOutputStream
import java.io.Closeable
import java.io.IOException
import java.io.OutputStream
import java.net.HttpURLConnection
import java.net.InetSocketAddress
import java.net.Proxy
import java.net.Socket
import java.net.SocketTimeoutException
import java.net.URI
import java.nio.ByteBuffer
import java.security.SecureRandom
import kotlin.concurrent.thread
import kotlin.math.ceil

private const val CAST_METRICS_LOG_WINDOW_NANOS = 5_000_000_000L
private const val CAST_HEARTBEAT_INTERVAL_NANOS = 2_000_000_000L
private const val CAST_ACK_TIMEOUT_NANOS = 4_000_000_000L
private const val CAST_SOCKET_IDLE_CHECK_MS = 1_000
private const val CAST_CONFIG_TIMEOUT_MS = 1_500

internal data class CaptureInsets(val left: Int, val top: Int, val right: Int, val bottom: Int) {
    companion object { val ZERO = CaptureInsets(0, 0, 0, 0) }
}

internal data class CaptureRect(val left: Int, val top: Int, val right: Int, val bottom: Int)

class CastService : Service() {
    private var projection: MediaProjection? = null
    private var reader: ImageReader? = null
    private var virtualDisplay: VirtualDisplay? = null
    private var captureThread: HandlerThread? = null
    private var captureHandler: Handler? = null
    private var displayManager: DisplayManager? = null
    private lateinit var castProfile: CastProfile
    private var captureWidth = 0
    private var captureHeight = 0
    private var legacyCropInsets = CaptureInsets.ZERO
    private var legacyCropRotation = 0
    @Volatile private var running = false
    private val frameAvailable = Object()
    private var latest: CapturedFrame? = null
    private var panelTarget: CastTarget? = null
    private var captureSpec: CastCaptureSpec? = null
    private val touch = CastTouchState()
    @Volatile private var socket: CastSocket? = null
    private var failed = false
    private var captureSequence = 0L
    private lateinit var captureCadence: CastCaptureCadence
    private lateinit var jpegQuality: CastJpegQuality
    private var sourceBitmap: Bitmap? = null
    private var sourcePixelBuffer: ByteBuffer? = null
    private var targetBitmap: Bitmap? = null
    private var targetCanvas: Canvas? = null
    private val jpegBuffer = ByteArrayOutputStream(64 * 1024)
    private val scalePaint = Paint(Paint.FILTER_BITMAP_FLAG)
    private val displayListener = object : DisplayManager.DisplayListener {
        override fun onDisplayAdded(displayId: Int) = Unit
        override fun onDisplayRemoved(displayId: Int) = Unit

        override fun onDisplayChanged(displayId: Int) {
            if (displayId == Display.DEFAULT_DISPLAY) captureHandler?.post { configureCapture() }
        }
    }
    private val projectionCallback = object : MediaProjection.Callback() {
        override fun onCapturedContentResize(width: Int, height: Int) {
            captureHandler?.post { configureCapture() }
        }

        override fun onStop() {
            stopCapture()
            socket?.close()
            socket = null
            reader?.close()
            reader = null
            stopSelf()
        }
    }

    override fun onStartCommand(intent: Intent?, flags: Int, startId: Int): Int {
        if (intent == null) return START_NOT_STICKY
        startForeground(1, notification())
        val info = intent.castInfo() ?: return START_NOT_STICKY
        val result = intent.getIntExtra("result", 0); val grant = intent.getParcelableExtra<Intent>("grant") ?: return START_NOT_STICKY
        val host = intent.getStringExtra("host") ?: return START_NOT_STICKY
        legacyCropInsets = CaptureInsets(
            intent.getIntExtra("inset_left", 0),
            intent.getIntExtra("inset_top", 0),
            intent.getIntExtra("inset_right", 0),
            intent.getIntExtra("inset_bottom", 0),
        )
        synchronized(frameAvailable) {
            latest = null
            running = true
        }
        failed = false
        captureSequence = 0L
        val profile = CastOptions(
            resolution = intent.getStringExtra("stream_resolution") ?: "auto",
            fps = intent.getIntExtra("stream_fps", 0),
            bitrateKbps = intent.getIntExtra("stream_bitrate_kbps", 0),
        ).profile(info)
        castProfile = profile
        jpegQuality = CastJpegQuality(maxOf(info.jpegQuality, CastProtocol.PREFERRED_JPEG_QUALITY), info.maxFrameBytes, profile.averageFrameBytes)
        report(STATE_CONNECTING)
        projection = (getSystemService(MEDIA_PROJECTION_SERVICE) as MediaProjectionManager).getMediaProjection(result, grant)
        projection!!.registerCallback(projectionCallback, Handler(Looper.getMainLooper()))
        captureThread = HandlerThread("bms-cast-capture").also { it.start() }
        captureHandler = Handler(requireNotNull(captureThread).looper)
        displayManager = getSystemService(DISPLAY_SERVICE) as DisplayManager
        legacyCropRotation = displayManager!!.getDisplay(Display.DEFAULT_DISPLAY)?.rotation ?: 0
        displayManager!!.registerDisplayListener(displayListener, Handler(Looper.getMainLooper()))
        thread(name = "bms-cast", isDaemon = true) { transmit(host, info, profile) }
        return START_NOT_STICKY
    }

    @Suppress("DEPRECATION")
    private fun captureDisplay(): CastSourceDisplay {
        val manager = getSystemService(WINDOW_SERVICE) as WindowManager
        val rotation = manager.defaultDisplay.rotation
        if (Build.VERSION.SDK_INT >= 30) {
            val metrics = manager.maximumWindowMetrics
            val bars = metrics.windowInsets.getInsets(WindowInsets.Type.systemBars() or WindowInsets.Type.displayCutout())
            return CastSourceDisplay(
                metrics.bounds.width(), metrics.bounds.height(), rotation,
                CaptureInsets(bars.left, bars.top, bars.right, bars.bottom),
            )
        }
        val size = Point().also { manager.defaultDisplay.getRealSize(it) }
        val insets = if (rotation == legacyCropRotation) legacyCropInsets else CaptureInsets.ZERO
        return CastSourceDisplay(size.x, size.y, rotation, insets)
    }

    private fun configureCapture() {
        if (!running) return
        val panel = synchronized(frameAvailable) { panelTarget } ?: return
        val source = captureDisplay()
        val spec = CastCaptureSpec(source, panel, castProfile.mediaTarget(panel))
        synchronized(frameAvailable) {
            if (!running || panel != panelTarget || spec == captureSpec) return
            captureSpec = spec
            latest = null
            touch.reset(spec)
        }
        val (width, height) = captureSizeFor(source.width, source.height, spec.media)
        val next = ImageReader.newInstance(width, height, PixelFormat.RGBA_8888, 2)
        next.setOnImageAvailableListener({ consumeImage(it, spec) }, captureHandler)
        val display = virtualDisplay
        if (display == null) {
            virtualDisplay = projection?.createVirtualDisplay(
                "BMS Cast",
                width,
                height,
                resources.displayMetrics.densityDpi,
                DisplayManager.VIRTUAL_DISPLAY_FLAG_AUTO_MIRROR,
                next.surface,
                null,
                null,
            )
            if (virtualDisplay == null) {
                next.close()
                failed = true
                stopCapture()
                report(STATE_FAILED, "无法创建屏幕录制画面")
                stopSelf()
                return
            }
        } else {
            if (width != captureWidth || height != captureHeight) {
                display.resize(width, height, resources.displayMetrics.densityDpi)
            }
            display.setSurface(next.surface)
        }
        val previous = reader
        reader = next
        captureWidth = width
        captureHeight = height
        captureCadence = CastCaptureCadence(castProfile.captureFps)
        Log.i("CastService", "[cast] capture source=${source.width}x${source.height} source_rotation=${source.rotation} recording=${width}x$height panel_rotation=${spec.panel.rotation}")
        previous?.setOnImageAvailableListener(null, null)
        previous?.close()
    }

    private fun consumeImage(source: ImageReader, spec: CastCaptureSpec) {
        if (!running || source !== reader) return
        try {
            val image = source.acquireLatestImage() ?: return
            val capturedAtNanos = SystemClock.elapsedRealtimeNanos()
            val imageWidth: Int
            val imageHeight: Int
            val sourceFrame = image.use {
                if (!captureCadence.shouldCapture(capturedAtNanos)) return
                imageWidth = it.width
                imageHeight = it.height
                copyCapturePixels(it) ?: return
            }
            val target = spec.media
            val display = spec.source
            val output = bitmap(targetBitmap, target.width, target.height)
            if (output !== targetBitmap) {
                targetBitmap = output
                targetCanvas = Canvas(output)
            }
            val layout = castLayoutFor(
                imageWidth = imageWidth,
                imageHeight = imageHeight,
                sourceWidth = display.width,
                sourceHeight = display.height,
                insets = display.insets,
                targetWidth = target.width,
                targetHeight = target.height,
            )
            val geometry = CastTouchGeometry(
                imageWidth = imageWidth,
                imageHeight = imageHeight,
                sourceWidth = display.width,
                sourceHeight = display.height,
                layout = layout.copy(dst = panelRectForMedia(layout.dst, target, spec.panel)),
            )
            /* Fit, don't fill: the phone picture stays complete and the panel letterboxes. */
            targetCanvas!!.drawColor(Color.BLACK)
            targetCanvas!!.drawBitmap(
                sourceFrame,
                Rect(layout.src.left, layout.src.top, layout.src.right, layout.src.bottom),
                Rect(layout.dst.left, layout.dst.top, layout.dst.right, layout.dst.bottom),
                scalePaint,
            )
            val encodeStartedAtNanos = SystemClock.elapsedRealtimeNanos()
            val encoded = compressJpeg(output) ?: return
            val frame = CapturedFrame(
                id = ++captureSequence,
                capture = spec,
                jpeg = encoded.bytes,
                quality = encoded.quality,
                capturedAtNanos = capturedAtNanos,
                encodeStartedAtNanos = encodeStartedAtNanos,
                encodeNanos = SystemClock.elapsedRealtimeNanos() - encodeStartedAtNanos,
                geometry = geometry,
            )
            synchronized(frameAvailable) {
                if (!running || spec !== captureSpec || spec.panel != panelTarget) return
                latest = frame
                frameAvailable.notifyAll()
            }
        } catch (_: IllegalStateException) {
            // 旋转或停止投屏时，正在读取的 ImageReader 可能已被关闭。
            return
        } catch (error: RuntimeException) {
            Log.e("CastService", "[cast] capture failed", error)
        }
    }

    private fun copyCapturePixels(image: Image): Bitmap? {
        val plane = image.planes[0]
        if (plane.pixelStride != 4 || plane.rowStride < image.width * 4 || plane.rowStride % 4 != 0) return null
        val paddedWidth = plane.rowStride / plane.pixelStride
        val requiredBytesLong = plane.rowStride.toLong() * image.height
        val minimumBytesLong = plane.rowStride.toLong() * (image.height - 1) + image.width * 4L
        if (requiredBytesLong > Int.MAX_VALUE) return null
        val requiredBytes = requiredBytesLong.toInt()
        val planePixels = plane.buffer.duplicate().apply { rewind() }
        if (planePixels.remaining().toLong() < minimumBytesLong) return null

        val sourceFrame = bitmap(sourceBitmap, paddedWidth, image.height).also { sourceBitmap = it }
        val sourcePixels = if (planePixels.remaining() >= requiredBytes) {
            planePixels.apply { limit(position() + requiredBytes) }
        } else {
            val staging = sourcePixelBuffer?.takeIf { it.capacity() >= requiredBytes }
                ?: ByteBuffer.allocateDirect(requiredBytes).also { sourcePixelBuffer = it }
            staging.clear()
            staging.put(planePixels)
            while (staging.position() < requiredBytes) staging.put(0.toByte())
            staging.flip()
            staging
        }
        sourceFrame.copyPixelsFromBuffer(sourcePixels)
        return sourceFrame
    }

    private fun bitmap(current: Bitmap?, width: Int, height: Int): Bitmap =
        current?.takeIf { it.width == width && it.height == height }
            ?: Bitmap.createBitmap(width, height, Bitmap.Config.ARGB_8888)

    private fun compressJpeg(bitmap: Bitmap): EncodedJpeg? {
        // 最多重编码一次，复杂画面沿用降低后的质量。
        repeat(2) {
            val quality = jpegQuality.current
            jpegBuffer.reset()
            if (!bitmap.compress(Bitmap.CompressFormat.JPEG, quality, jpegBuffer)) return null
            val bytes = jpegBuffer.size()
            if (bytes == 0) return null
            if (jpegQuality.recordSize(bytes)) return EncodedJpeg(jpegBuffer.toByteArray(), quality)
            if (quality == jpegQuality.current) return null
        }
        return null
    }

    /** 将 ESP 已显示画面上的触点映射回手机坐标。 */
    private fun handleTouch(event: TouchEvent) {
        synchronized(frameAvailable) {
            val (from, to, tap) = touch.update(event) ?: return
            val injected = if (tap) {
                CastAccessibilityService.tap(from.first, from.second)
            } else {
                CastAccessibilityService.swipe(from.first, from.second, to.first, to.second)
            }
            if (!injected) Log.i("CastService", "[cast] touch injection unavailable")
        }
    }

    private fun awaitFrame(
        previousFrameId: Long,
        heartbeatAtNanos: Long,
        window: CastAckWindow<SentCastFrame>,
        receiverFailure: () -> Exception?,
    ): CapturedFrame? = synchronized(frameAvailable) {
        while (running) {
            receiverFailure()?.let { throw it }
            val now = SystemClock.elapsedRealtimeNanos()
            val ackDeadline = window.oldestSentAtNanos?.plus(CAST_ACK_TIMEOUT_NANOS)
            if (ackDeadline != null && now >= ackDeadline) throw IOException("设备确认画面超时")
            val frame = latest
            if (window.hasRoom && frame != null && frame.id != previousFrameId) return@synchronized frame
            val waitNanos = (ackDeadline ?: heartbeatAtNanos) - now
            if (waitNanos <= 0L) break
            frameAvailable.wait(waitNanos / 1_000_000L, (waitNanos % 1_000_000L).toInt())
        }
        null
    }

    private fun streamCast(connection: CastSocket, info: CastInfo) {
        val window = CastAckWindow<SentCastFrame>(info.sendWindow)
        val metrics = CastSenderMetrics()
        var receiverFailure: Exception? = null
        synchronized(frameAvailable) { touch.reset(captureSpec?.takeIf { it.panel == panelTarget }) }

        fun record(receipt: CastAckWindow.Receipt<SentCastFrame>?) {
            if (receipt == null) return
            metrics.record(receipt.value, receipt.acknowledgedAtNanos)
        }

        val receiver = thread(name = "bms-cast-ack", isDaemon = true) {
            try {
                while (running) {
                    when (val inbound = connection.readFrame()) {
                        is CastInbound.Ack -> synchronized(frameAvailable) {
                            record(window.acknowledge(inbound.sequence, SystemClock.elapsedRealtimeNanos()) {
                                touch.acknowledge(it.capture, it.geometry)
                            })
                            frameAvailable.notifyAll()
                        }
                        is CastInbound.Touch -> handleTouch(inbound.event)
                        CastInbound.ReadIdle -> Unit
                        CastInbound.DeviceExit -> {
                            Log.i("CastService", "[cast] device ended the cast session")
                            stopCapture()
                            report(STATE_STOPPED)
                            stopSelf()
                            return@thread
                        }
                        null -> throw IOException("设备中断投屏连接")
                    }
                    synchronized(frameAvailable) {
                        val sentAt = window.oldestSentAtNanos
                        if (sentAt != null && SystemClock.elapsedRealtimeNanos() - sentAt >= CAST_ACK_TIMEOUT_NANOS) {
                            throw IOException("设备确认画面超时")
                        }
                    }
                }
            } catch (error: Exception) {
                synchronized(frameAvailable) {
                    receiverFailure = error
                    frameAvailable.notifyAll()
                }
            } finally {
                // 读取失败或设备退出时，关闭连接以唤醒可能阻塞在写入的发送线程。
                runCatching { connection.close() }
            }
        }

        try {
            var sequence = 1
            var sentFrameId = 0L
            var heartbeatAtNanos = SystemClock.elapsedRealtimeNanos() + CAST_HEARTBEAT_INTERVAL_NANOS
            while (running) {
                val frame = awaitFrame(sentFrameId, heartbeatAtNanos, window) { receiverFailure }
                if (!running) return
                val sentAtNanos = SystemClock.elapsedRealtimeNanos()
                heartbeatAtNanos = sentAtNanos + CAST_HEARTBEAT_INTERVAL_NANOS
                if (frame == null) {
                    connection.sendHeartbeat()
                    Log.i("CastService", "[cast] heartbeat sent")
                    continue
                }
                val sent = SentCastFrame(
                    coalescedFrames = (frame.id - sentFrameId - 1L).coerceAtLeast(0L),
                    jpegBytes = frame.jpeg.size,
                    quality = frame.quality,
                    capturedAtNanos = frame.capturedAtNanos,
                    copyScaleNanos = frame.encodeStartedAtNanos - frame.capturedAtNanos,
                    encodeNanos = frame.encodeNanos,
                    sentAtNanos = sentAtNanos,
                    capture = frame.capture,
                    geometry = frame.geometry,
                )
                // 先登记序号。即使 ACK 比 write 返回更早，读线程仍能确认这一帧。
                val reserved = synchronized(frameAvailable) {
                    if (!running || frame.capture !== captureSpec || frame.capture.panel != panelTarget) {
                        return@synchronized false
                    }
                    window.reserve(sequence, sentAtNanos, sent)
                    true
                }
                if (!reserved) continue
                val wireBytes = connection.sendJpeg(sequence, frame)
                val writtenAtNanos = SystemClock.elapsedRealtimeNanos()
                synchronized(frameAvailable) {
                    sent.wireBytes = wireBytes
                    sent.writeNanos = writtenAtNanos - sentAtNanos
                    record(window.completeWrite())
                }
                if (sentFrameId == 0L) {
                    Log.i("CastService", "[cast] first frame sent id=${frame.id} seq=$sequence bytes=${frame.jpeg.size} quality=${frame.quality}")
                }
                sentFrameId = frame.id
                sequence = if (sequence == Int.MAX_VALUE) 1 else sequence + 1
            }
        } catch (error: IOException) {
            throw synchronized(frameAvailable) { receiverFailure ?: error }
        } finally {
            runCatching { connection.close() }
            receiver.join()
        }
    }

    private fun stopCapture() = synchronized(frameAvailable) {
        running = false
        latest = null
        panelTarget = null
        captureSpec = null
        touch.reset(null)
        frameAvailable.notifyAll()
    }

    private fun transmit(host: String, info: CastInfo, profile: CastProfile) {
        var firstFailure: Exception? = null
        for (attempt in 1..3) {
            if (!running) break
            try {
                report(if (attempt == 1) STATE_CONNECTING else STATE_RETRYING)
                CastSocket(host).use { connection ->
                    socket = connection
                    if (!running) return
                    val panel = info.targetForPanelRotation(readCastPanelRotation(host))
                    synchronized(frameAvailable) {
                        if (!running) return
                        if (panel != panelTarget) {
                            panelTarget = panel
                            latest = null
                            touch.reset(null)
                        }
                    }
                    captureHandler?.post { configureCapture() }
                    Log.i("CastService", "[cast] connected attempt=$attempt host=$host rotation=${panel.rotation} window=${info.sendWindow} " +
                        "capture_fps=${profile.captureFps} jpeg=${profile.mediaTargets.joinToString { "${it.width}x${it.height}" }} " +
                        "target_kbps=${profile.targetKbps}")
                    report(STATE_STREAMING)
                    streamCast(connection, info)
                }
                return
            } catch (e: Exception) {
                if (!running) break
                if (firstFailure == null) firstFailure = e
                Log.e("CastService", "[cast] attempt=$attempt failed", e)
                if (attempt < 3 && running) {
                    report(STATE_RETRYING)
                    Thread.sleep(1_000)
                }
            } finally {
                socket = null
            }
        }
        if (running && firstFailure != null) {
            failed = true
            report(STATE_FAILED, "投屏连接失败（已重试 3 次）：${firstFailure.message ?: firstFailure.javaClass.simpleName}")
        }
        stopSelf()
    }
    private fun report(state: String, detail: String? = null) {
        currentState = state
        sendBroadcast(Intent(ACTION_STATUS).setPackage(packageName).putExtra(EXTRA_STATE, state).putExtra(EXTRA_DETAIL, detail))
    }
    override fun onDestroy() {
        stopCapture()
        socket?.close()
        socket = null
        displayManager?.unregisterDisplayListener(displayListener)
        displayManager = null
        reader?.close()
        reader = null
        virtualDisplay?.release()
        virtualDisplay = null
        captureHandler?.removeCallbacksAndMessages(null)
        captureHandler = null
        captureThread?.quitSafely()
        captureThread = null
        projection?.unregisterCallback(projectionCallback)
        projection?.stop()
        projection = null
        if (!failed) report(STATE_STOPPED)
        super.onDestroy()
    }
    override fun onBind(intent: Intent?): IBinder? = null
    private fun notification(): Notification { val manager = getSystemService(NOTIFICATION_SERVICE) as NotificationManager; val channel = NotificationChannel("cast", "两轮智控", NotificationManager.IMPORTANCE_LOW); manager.createNotificationChannel(channel); return Notification.Builder(this, "cast").setContentTitle("两轮智控投屏中").setSmallIcon(android.R.drawable.presence_video_online).build() }
    companion object {
        const val ACTION_STATUS = "com.fuckingbms.cast.STATUS"
        const val EXTRA_STATE = "state"
        const val EXTRA_DETAIL = "detail"
        const val STATE_CONNECTING = "connecting"
        const val STATE_RETRYING = "retrying"
        const val STATE_STREAMING = "streaming"
        const val STATE_FAILED = "failed"
        const val STATE_STOPPED = "stopped"
        @Volatile var currentState = STATE_STOPPED
            private set

        internal fun intent(
            context: Context,
            result: Int,
            grant: Intent,
            host: String,
            info: CastInfo,
            insets: CaptureInsets = CaptureInsets.ZERO,
            options: CastOptions = CastOptions(),
        ) = Intent(context, CastService::class.java).apply {
            putExtra("result", result)
            putExtra("grant", grant)
            putExtra("stream_resolution", options.resolution)
            putExtra("stream_fps", options.fps)
            putExtra("stream_bitrate_kbps", options.bitrateKbps)
            putExtra("host", host)
            putExtra("physical_width", info.physicalWidth)
            putExtra("physical_height", info.physicalHeight)
            putExtra("codec", info.codec)
            putExtra("jpeg_quality", info.jpegQuality)
            putExtra("target_fps", info.targetFps)
            putExtra("max_frame_bytes", info.maxFrameBytes)
            putExtra("pipeline_frames", info.pipelineFrames ?: 0)
            putExtra("pipeline_fps", info.pipelineFps ?: 0)
            putExtra("pipeline_targets", info.orientations.flatMap {
                listOf(it.pipelineFrameWidth ?: 0, it.pipelineFrameHeight ?: 0)
            }.toIntArray())
            putExtra("targets", info.orientations.flatMap { listOf(it.rotation, it.width, it.height) }.toIntArray())
            putExtra("inset_left", insets.left)
            putExtra("inset_top", insets.top)
            putExtra("inset_right", insets.right)
            putExtra("inset_bottom", insets.bottom)
        }
    }
}

internal fun captureSizeFor(sourceWidth: Int, sourceHeight: Int, target: CastTarget): Pair<Int, Int> {
    require(sourceWidth > 0 && sourceHeight > 0)
    // 横竖不同时也按手机方向采集，避免为了黑边增大中间图像。
    val (width, height) = if ((sourceWidth > sourceHeight) == target.landscape) {
        target.width to target.height
    } else {
        target.height to target.width
    }
    val scale = maxOf(width.toDouble() / sourceWidth, height.toDouble() / sourceHeight)
    return ceil(sourceWidth * scale).toInt() to ceil(sourceHeight * scale).toInt()
}

/** Converts the JPEG letterbox rectangle to the physical touch coordinates advertised by the panel. */
internal fun panelRectForMedia(rect: CaptureRect, media: CastTarget, panel: CastTarget): CaptureRect {
    fun boundary(position: Int, mediaSize: Int, panelSize: Int): Int =
        (position * panelSize + mediaSize - 1) / mediaSize

    return CaptureRect(
        boundary(rect.left, media.width, panel.width),
        boundary(rect.top, media.height, panel.height),
        boundary(rect.right, media.width, panel.width),
        boundary(rect.bottom, media.height, panel.height),
    )
}

internal class CastCaptureCadence(targetFps: Int) {
    private val periodNanos = 1_000_000_000L / targetFps
    private val earlyToleranceNanos = minOf(2_000_000L, periodNanos / 8L)
    private var deadlineNanos: Long? = null

    fun shouldCapture(nowNanos: Long): Boolean {
        val deadline = deadlineNanos ?: nowNanos
        if (nowNanos < deadline - earlyToleranceNanos) return false
        // 沿用定时基准，防止回调抖动累积。阻塞后跳过过期的帧。
        deadlineNanos = maxOf(deadline + periodNanos, nowNanos + periodNanos / 2L)
        return true
    }
}

internal class CastJpegQuality(
    private val preferred: Int,
    private val limit: Int,
    private val averageFrameBytes: Int? = null,
) {
    var current = preferred
        private set
    private var smallFrames = 0
    private var softSamples = 0
    private var softTotal = 0L

    fun recordSize(bytes: Int): Boolean {
        if (bytes > limit) {
            val reduction = maxOf(8, (((bytes - limit).toLong() * 24) / limit).coerceAtMost(100L).toInt())
            current = (current - reduction).coerceAtLeast(45)
            smallFrames = 0
            resetAverage()
            return false
        }
        if (averageFrameBytes != null) {
            adjustAverage(bytes, averageFrameBytes)
            return true
        }
        if (current < preferred && bytes.toLong() * 10 <= limit.toLong() * 7) {
            if (++smallFrames >= 8) {
                current = minOf(current + 3, preferred)
                smallFrames = 0
            }
        } else {
            smallFrames = 0
        }
        return true
    }

    private fun adjustAverage(bytes: Int, target: Int) {
        softTotal += bytes
        if (++softSamples < 8) return
        // 用一小段画面的平均值调节后续 JPEG 质量，保留帧大小随画面复杂度变化的空间。
        val average = (softTotal / softSamples).toInt()
        if (average.toLong() * 100 > target.toLong() * 110) {
            val reduction = (((average - target).toLong() * 16) / target).coerceIn(2L, 12L).toInt()
            current = (current - reduction).coerceAtLeast(45)
        } else if (average.toLong() * 100 < target.toLong() * 82) {
            current = (current + 2).coerceAtMost(preferred)
        }
        resetAverage()
    }

    private fun resetAverage() {
        softSamples = 0
        softTotal = 0
    }
}

private data class EncodedJpeg(val bytes: ByteArray, val quality: Int)

private data class CapturedFrame(
    val id: Long,
    val capture: CastCaptureSpec,
    val jpeg: ByteArray,
    val quality: Int,
    val capturedAtNanos: Long,
    val encodeStartedAtNanos: Long,
    val encodeNanos: Long,
    val geometry: CastTouchGeometry,
)

// 确认窗口只保留统计和触摸映射，JPEG 在写入后即可释放。
private data class SentCastFrame(
    val coalescedFrames: Long,
    val jpegBytes: Int,
    val quality: Int,
    val capturedAtNanos: Long,
    val copyScaleNanos: Long,
    val encodeNanos: Long,
    val sentAtNanos: Long,
    val capture: CastCaptureSpec,
    val geometry: CastTouchGeometry,
) {
    var wireBytes: Int = 0
    var writeNanos: Long = 0L
}

private class CastSenderMetrics {
    private var startedAtNanos = SystemClock.elapsedRealtimeNanos()
    private var sentFrames = 0L
    private var coalescedFrames = 0L
    private var totalJpegBytes = 0L
    private var totalWireBytes = 0L
    private var totalQuality = 0L
    private var totalCopyScaleNanos = 0L
    private var totalEncodeNanos = 0L
    private var totalWriteNanos = 0L
    private var totalAckNanos = 0L
    private var totalFrameAgeNanos = 0L
    private var maxFrameAgeNanos = 0L

    fun record(frame: SentCastFrame, acknowledgedAtNanos: Long) {
        val ackNanos = (acknowledgedAtNanos - frame.sentAtNanos).coerceAtLeast(0L)
        val frameAgeNanos = (acknowledgedAtNanos - frame.capturedAtNanos).coerceAtLeast(0L)
        ++sentFrames
        coalescedFrames += frame.coalescedFrames
        totalJpegBytes += frame.jpegBytes
        totalWireBytes += frame.wireBytes
        totalQuality += frame.quality
        totalCopyScaleNanos += frame.copyScaleNanos
        totalEncodeNanos += frame.encodeNanos
        totalWriteNanos += frame.writeNanos
        totalAckNanos += ackNanos
        totalFrameAgeNanos += frameAgeNanos
        maxFrameAgeNanos = maxOf(maxFrameAgeNanos, frameAgeNanos)

        val elapsedNanos = acknowledgedAtNanos - startedAtNanos
        if (elapsedNanos < CAST_METRICS_LOG_WINDOW_NANOS) return
        val elapsedSeconds = elapsedNanos / 1_000_000_000.0
        Log.i(
            "CastService",
            "[cast] sent=$sentFrames coalesced=$coalescedFrames fps=${sentFrames / elapsedSeconds} " +
                "wire_kbps=${totalWireBytes * 8.0 / 1_000.0 / elapsedSeconds} " +
                "avg_bytes=${totalJpegBytes / sentFrames} avg_quality=${totalQuality.toDouble() / sentFrames} " +
                "avg_copy_scale_ms=${averageMs(totalCopyScaleNanos)} " +
                "avg_encode_ms=${averageMs(totalEncodeNanos)} avg_write_ms=${averageMs(totalWriteNanos)} " +
                "avg_send_ack_ms=${averageMs(totalAckNanos)} avg_ack_age_ms=${averageMs(totalFrameAgeNanos)} " +
                "max_ack_age_ms=${maxFrameAgeNanos.toDouble() / 1_000_000.0}",
        )
        startedAtNanos = acknowledgedAtNanos
        sentFrames = 0L
        coalescedFrames = 0L
        totalJpegBytes = 0L
        totalWireBytes = 0L
        totalQuality = 0L
        totalCopyScaleNanos = 0L
        totalEncodeNanos = 0L
        totalWriteNanos = 0L
        totalAckNanos = 0L
        totalFrameAgeNanos = 0L
        maxFrameAgeNanos = 0L
    }

    private fun averageMs(nanos: Long): Double = nanos.toDouble() / sentFrames / 1_000_000.0
}

private fun Intent.castInfo(): CastInfo? = runCatching {
    val values = getIntArrayExtra("targets") ?: error("缺少投屏方向")
    require(values.size >= 6 && values.size % 3 == 0)
    val pipelineTargets = getIntArrayExtra("pipeline_targets")
    CastInfo(
        physicalWidth = getIntExtra("physical_width", 0),
        physicalHeight = getIntExtra("physical_height", 0),
        orientations = values.asList().chunked(3).mapIndexed { index, target ->
            CastTarget(
                rotation = target[0],
                width = target[1],
                height = target[2],
                pipelineFrameWidth = pipelineTargets?.getOrNull(index * 2),
                pipelineFrameHeight = pipelineTargets?.getOrNull(index * 2 + 1),
            )
        },
        codec = getStringExtra("codec") ?: error("缺少投屏编码"),
        jpegQuality = getIntExtra("jpeg_quality", 0),
        targetFps = getIntExtra("target_fps", 0),
        maxFrameBytes = getIntExtra("max_frame_bytes", 0),
        pipelineFrames = getIntExtra("pipeline_frames", 0),
        pipelineFps = getIntExtra("pipeline_fps", 0),
    )
}.getOrNull()

private fun readCastPanelRotation(host: String): Int {
    // 在握手完成后读取。ESP 投屏期间会暂停应用屏幕设置。
    val url = URI("http://$host/api/config").toURL()
    val connection = (url.openConnection(Proxy.NO_PROXY) as HttpURLConnection).apply {
        connectTimeout = CAST_CONFIG_TIMEOUT_MS
        readTimeout = CAST_CONFIG_TIMEOUT_MS
        instanceFollowRedirects = false
        useCaches = false
        setRequestProperty("Connection", "close")
    }
    return try {
        check(connection.responseCode == HttpURLConnection.HTTP_OK) { "无法读取设备屏幕方向" }
        connection.inputStream.bufferedReader().use { parseCastPanelRotation(it.readText()) }
    } finally {
        connection.disconnect()
    }
}

private class CastSocket(host: String) : Closeable {
    private val endpoint = URI("http://$host")
    private val socket = Socket()
    private val output: OutputStream
    private val input: BufferedInputStream
    private val random = SecureRandom()
    private val packet = ByteArray(CastProtocol.MAX_CLIENT_PACKET_BYTES)

    init {
        try {
            socket.connect(InetSocketAddress(requireNotNull(endpoint.host), if (endpoint.port >= 0) endpoint.port else 80), 4_000)
            socket.soTimeout = 4_000
            socket.tcpNoDelay = true
            output = socket.getOutputStream()
            input = BufferedInputStream(socket.getInputStream())
            val key = Base64.encodeToString(ByteArray(16).also { random.nextBytes(it) }, Base64.NO_WRAP)
            output.write("GET /cast HTTP/1.1\r\nHost: $host\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Version: 13\r\nSec-WebSocket-Key: $key\r\n\r\n".toByteArray())
            val response = generateSequence { readLine() }.takeWhile { it.isNotEmpty() }.toList()
            val status = response.firstOrNull().orEmpty()
            Log.i("CastService", "[cast] handshake response=${status.ifEmpty { "<empty>" }} headers=${response.size}")
            check(status.contains(" 101 ")) {
                if (status.contains(" 404 ")) {
                    "设备固件未启用投屏模块（缺少 /cast），请刷入包含 cast 模块的固件"
                } else {
                    "WebSocket 握手失败：${status.ifEmpty { "无响应" }}"
                }
            }
            socket.soTimeout = CAST_SOCKET_IDLE_CHECK_MS
        } catch (error: Exception) {
            runCatching { socket.close() }
            throw error
        }
    }

    fun sendJpeg(sequence: Int, frame: CapturedFrame): Int {
        val length = CastProtocol.writeMaskedJpeg(packet, random.nextInt(), sequence, frame.capture.media.rotation, frame.jpeg)
        output.write(packet, 0, length)
        return length
    }

    fun sendHeartbeat() {
        val length = CastProtocol.writeMaskedHeartbeat(packet, random.nextInt())
        output.write(packet, 0, length)
    }

    /** Reads inbound frames independently of the sender, including while the picture is idle. */
    fun readFrame(): CastInbound? {
        val first = try {
            input.read()
        } catch (_: SocketTimeoutException) {
            return CastInbound.ReadIdle
        }
        if (first < 0) return null
        val second = input.read()
        if (first != 0x82 || second < 0) {
            Log.e("CastService", "[cast] invalid frame header first=$first second=$second")
            return null
        }
        val length = when {
            second <= 125 -> second
            second == 126 -> readLength(2)
            else -> readLength(8)
        }
        if (length < 0 || length > CastProtocol.MAX_INBOUND_FRAME_BYTES) {
            Log.e("CastService", "[cast] invalid frame length=$length")
            return null
        }
        val data = ByteArray(length)
        var offset = 0
        while (offset < data.size) {
            val read = input.read(data, offset, data.size - offset)
            if (read < 0) {
                Log.e("CastService", "[cast] frame socket closed offset=$offset")
                return null
            }
            offset += read
        }
        CastProtocol.ackSequence(data)?.let { return CastInbound.Ack(it) }
        if (CastProtocol.exitRequest(data)) return CastInbound.DeviceExit
        CastProtocol.inputEvent(data)?.let { return CastInbound.Touch(it) }
        Log.e("CastService", "[cast] unexpected frame length=${data.size}")
        return null
    }

    private fun readLength(bytes: Int): Int {
        var value = 0L
        repeat(bytes) {
            val next = input.read()
            if (next < 0) return -1
            value = (value shl 8) or next.toLong()
        }
        return if (value > Int.MAX_VALUE) -1 else value.toInt()
    }
    private fun readLine(): String { val bytes = ArrayList<Byte>(); while (true) { val value = input.read(); if (value < 0 || value == '\n'.code) return bytes.toByteArray().toString(Charsets.ISO_8859_1).trimEnd('\r'); bytes += value.toByte() } }
    override fun close() { socket.close() }
}

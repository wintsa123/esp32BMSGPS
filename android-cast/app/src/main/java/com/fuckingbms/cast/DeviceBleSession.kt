package com.fuckingbms.cast

import android.Manifest
import android.annotation.SuppressLint
import android.bluetooth.BluetoothDevice
import android.bluetooth.BluetoothGatt
import android.bluetooth.BluetoothGattCallback
import android.bluetooth.BluetoothGattCharacteristic
import android.bluetooth.BluetoothGattDescriptor
import android.bluetooth.BluetoothGattService
import android.bluetooth.BluetoothManager
import android.bluetooth.BluetoothProfile
import android.bluetooth.le.ScanCallback
import android.bluetooth.le.ScanFilter
import android.bluetooth.le.ScanResult
import android.bluetooth.le.ScanSettings
import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import android.content.pm.PackageManager
import android.os.Build
import android.os.Handler
import android.os.Looper
import android.os.ParcelUuid
import android.os.SystemClock
import org.json.JSONArray
import org.json.JSONObject
import java.io.ByteArrayOutputStream
import java.io.IOException
import java.util.UUID
import java.util.concurrent.CountDownLatch
import java.util.concurrent.TimeUnit
import java.util.concurrent.atomic.AtomicInteger

internal enum class DeviceBleState { DISCONNECTED, SCANNING, CONNECTING, CONNECTED, ERROR }

internal data class DeviceBleStatus(val state: DeviceBleState, val detail: String? = null) {
    fun toBridgeJson(): String = JSONObject()
        .put("state", state.name)
        .put("error", if (state == DeviceBleState.ERROR) detail else null)
        .toString()
}

internal fun bleRequestFragments(payload: ByteArray, mtu: Int, music: Boolean = false): List<ByteArray> {
    require(payload.size <= DeviceBleSession.MAX_REQUEST_BYTES) { "BLE 请求过大" }
    val chunkSize = (mtu.coerceAtLeast(23) - 4).coerceAtLeast(1)
    return payload.asList().chunked(chunkSize).mapIndexed { index, values ->
        val start = if (index == 0) 1 else 0
        val end = if ((index + 1) * chunkSize >= payload.size) 2 else 0
        val binary = if (music) 4 else 0
        byteArrayOf((start or end or binary).toByte()) + values.toByteArray()
    }
}

internal class BleResponseAssembler {
    private val bytes = ByteArrayOutputStream()

    fun accept(chunk: ByteArray): ByteArray? {
        require(chunk.isNotEmpty()) { "BLE 响应分片为空" }
        val flags = chunk[0].toInt() and 0xff
        require(flags and 0xfc == 0) { "BLE 响应分片标记无效" }
        if (flags and 1 != 0) bytes.reset() else require(bytes.size() > 0) { "BLE 响应缺少起始分片" }
        bytes.write(chunk, 1, chunk.size - 1)
        require(bytes.size() <= DeviceBleSession.MAX_RESPONSE_BYTES) { "BLE 响应过大" }
        return if (flags and 2 != 0) bytes.toByteArray().also { bytes.reset() } else null
    }

    fun reset() = bytes.reset()
}

@SuppressLint("MissingPermission")
internal class DeviceBleSession(
    private val context: Context,
    private val onStateChanged: (DeviceBleState, String?) -> Unit,
) : DeviceTransport {
    @Volatile var status = DeviceBleStatus(DeviceBleState.DISCONNECTED)
        private set
    val state: DeviceBleState get() = status.state
    val connected: Boolean get() = state == DeviceBleState.CONNECTED
    val connectedAddress: String? get() = address

    private val mainHandler = Handler(Looper.getMainLooper())
    private val requestIds = AtomicInteger(1)
    private val requestLock = Any()
    private val assembler = BleResponseAssembler()
    private var scanCallback: ScanCallback? = null
    @Volatile private var gatt: BluetoothGatt? = null
    private var serviceDiscoveryScheduled = false
    private var requestCharacteristic: BluetoothGattCharacteristic? = null
    private var responseCharacteristic: BluetoothGattCharacteristic? = null
    private var notificationRetryCount = 0
    @Volatile private var quietConnection = false
    @Volatile private var mtu = DEFAULT_MTU
    private var address: String? = null
    @Volatile private var writeLatch: CountDownLatch? = null
    @Volatile private var responseLatch: CountDownLatch? = null
    @Volatile private var pendingResponse: JSONObject? = null
    @Volatile private var pendingFailure: Throwable? = null

    private val scanTimeout = Runnable { fail("未发现支持设备 BLE 服务", closeGatt = false) }
    private val connectionTimeout = Runnable {
        if (state == DeviceBleState.CONNECTING) fail("设备蓝牙连接超时，请确认面板已开机并完成配对后重试")
    }

    private val bondReceiver = object : BroadcastReceiver() {
        override fun onReceive(context: Context, intent: Intent) {
            if (intent.action != BluetoothDevice.ACTION_BOND_STATE_CHANGED || state != DeviceBleState.CONNECTING) return
            val device = if (Build.VERSION.SDK_INT >= 33) {
                intent.getParcelableExtra(BluetoothDevice.EXTRA_DEVICE, BluetoothDevice::class.java)
            } else {
                @Suppress("DEPRECATION") intent.getParcelableExtra(BluetoothDevice.EXTRA_DEVICE)
            } ?: return
            val currentGatt = gatt ?: return
            if (device.address != currentGatt.device.address) return
            when (intent.getIntExtra(BluetoothDevice.EXTRA_BOND_STATE, -1)) {
                BluetoothDevice.BOND_BONDED -> discoverServicesWhenEncrypted()
                BluetoothDevice.BOND_NONE -> fail("设备蓝牙配对失败")
            }
        }
    }

    private val gattCallback = object : BluetoothGattCallback() {
        override fun onConnectionStateChange(gatt: BluetoothGatt, status: Int, newState: Int) {
            if (gatt !== this@DeviceBleSession.gatt) return
            if (status != BluetoothGatt.GATT_SUCCESS) {
                fail("设备蓝牙连接失败：$status")
            } else if (newState == BluetoothProfile.STATE_CONNECTED && state == DeviceBleState.CONNECTING) {
                gatt.requestMtu(MAX_MTU)
                when (gatt.device.bondState) {
                    BluetoothDevice.BOND_BONDED -> discoverServicesWhenEncrypted()
                    BluetoothDevice.BOND_BONDING -> Unit
                    else -> if (!gatt.device.createBond()) {
                        fail("无法建立设备蓝牙配对")
                    }
                }
            } else if (newState == BluetoothProfile.STATE_DISCONNECTED) {
                if (state == DeviceBleState.CONNECTING) {
                    fail("设备蓝牙在连接过程中断开，请重试")
                } else {
                    clearGatt()
                    releasePending(IOException("设备蓝牙已断开"))
                    updateState(DeviceBleState.DISCONNECTED, "设备蓝牙已断开，可点击重试")
                }
            }
        }

        override fun onMtuChanged(gatt: BluetoothGatt, mtu: Int, status: Int) {
            if (gatt === this@DeviceBleSession.gatt && status == BluetoothGatt.GATT_SUCCESS) this@DeviceBleSession.mtu = mtu
        }

        override fun onServicesDiscovered(gatt: BluetoothGatt, status: Int) {
            if (gatt !== this@DeviceBleSession.gatt || state != DeviceBleState.CONNECTING) return
            val service: BluetoothGattService? = gatt.getService(SERVICE_UUID)
            requestCharacteristic = service?.getCharacteristic(REQUEST_UUID)
            responseCharacteristic = service?.getCharacteristic(RESPONSE_UUID)
            val response = responseCharacteristic
            if (status != BluetoothGatt.GATT_SUCCESS || requestCharacteristic == null || response == null) {
                fail("未发现支持设备 BLE 服务")
                return
            }
            if (!gatt.setCharacteristicNotification(response, true)) {
                fail("无法订阅设备 BLE 响应")
                return
            }
            val descriptor = response.getDescriptor(CCCD_UUID) ?: run {
                fail("设备 BLE 响应描述符缺失")
                return
            }
            notificationRetryCount = 0
            writeNotificationDescriptor(gatt, descriptor)
        }

        override fun onDescriptorWrite(gatt: BluetoothGatt, descriptor: BluetoothGattDescriptor, status: Int) {
            if (gatt !== this@DeviceBleSession.gatt || state != DeviceBleState.CONNECTING ||
                descriptor.uuid != CCCD_UUID || descriptor.characteristic !== responseCharacteristic
            ) return
            if (status != BluetoothGatt.GATT_SUCCESS && notificationRetryCount < MAX_NOTIFICATION_RETRIES) {
                notificationRetryCount++
                mainHandler.postDelayed({
                    if (this@DeviceBleSession.gatt === gatt) writeNotificationDescriptor(gatt, descriptor)
                }, NOTIFICATION_RETRY_DELAY_MS)
                return
            }
            if (status == BluetoothGatt.GATT_SUCCESS) updateState(DeviceBleState.CONNECTED, null)
            else fail("启用设备 BLE 响应失败：$status")
        }

        private fun writeNotificationDescriptor(gatt: BluetoothGatt, descriptor: BluetoothGattDescriptor) {
            val started = if (Build.VERSION.SDK_INT >= 33) {
                gatt.writeDescriptor(descriptor, BluetoothGattDescriptor.ENABLE_NOTIFICATION_VALUE) == BluetoothGatt.GATT_SUCCESS
            } else {
                @Suppress("DEPRECATION")
                descriptor.value = BluetoothGattDescriptor.ENABLE_NOTIFICATION_VALUE
                @Suppress("DEPRECATION") gatt.writeDescriptor(descriptor)
            }
            if (!started) fail("无法启用设备 BLE 响应")
        }

        override fun onCharacteristicWrite(gatt: BluetoothGatt, characteristic: BluetoothGattCharacteristic, status: Int) {
            if (gatt !== this@DeviceBleSession.gatt || characteristic !== requestCharacteristic) return
            if (status != BluetoothGatt.GATT_SUCCESS) pendingFailure = IOException("设备 BLE 写入失败：$status")
            writeLatch?.countDown()
        }

        @Deprecated("Deprecated in Java")
        override fun onCharacteristicChanged(gatt: BluetoothGatt, characteristic: BluetoothGattCharacteristic) {
            if (gatt !== this@DeviceBleSession.gatt || characteristic !== responseCharacteristic) return
            @Suppress("DEPRECATION") acceptResponse(characteristic.value ?: ByteArray(0))
        }

        override fun onCharacteristicChanged(gatt: BluetoothGatt, characteristic: BluetoothGattCharacteristic, value: ByteArray) {
            if (gatt !== this@DeviceBleSession.gatt || characteristic !== responseCharacteristic) return
            acceptResponse(value)
        }
    }

    init {
        val filter = IntentFilter(BluetoothDevice.ACTION_BOND_STATE_CHANGED)
        // 配对状态是受保护的系统广播，由独立的蓝牙进程发送。
        if (Build.VERSION.SDK_INT >= 33) context.registerReceiver(bondReceiver, filter, Context.RECEIVER_EXPORTED)
        else @Suppress("DEPRECATION") context.registerReceiver(bondReceiver, filter)
    }

    fun start() {
        if (state in setOf(DeviceBleState.SCANNING, DeviceBleState.CONNECTING, DeviceBleState.CONNECTED)) return
        val manager = context.getSystemService(Context.BLUETOOTH_SERVICE) as BluetoothManager
        val adapter = manager.adapter
        val scanner = adapter?.bluetoothLeScanner
        if (adapter == null || !adapter.isEnabled || scanner == null) {
            updateState(DeviceBleState.ERROR, "请先开启手机蓝牙")
            return
        }
        val deadline = SystemClock.uptimeMillis() + CONNECTION_TIMEOUT_MS
        // 系统可能已经通过 HID 连上面板，此时面板不再广播，仍可在同一连接上发现控制服务。
        val systemPanel = runCatching {
            manager.getConnectedDevices(BluetoothProfile.GATT).filter { device ->
                device.name == PANEL_NAME || device.uuids?.any { it.uuid == SERVICE_UUID } == true
            }.singleOrNull()
        }.getOrNull()
        if (systemPanel != null) {
            beginConnection(systemPanel, deadline)
            return
        }
        val filter = ScanFilter.Builder().setServiceUuid(ParcelUuid(SERVICE_UUID)).build()
        val settings = ScanSettings.Builder().setScanMode(ScanSettings.SCAN_MODE_LOW_LATENCY).build()
        val callback = object : ScanCallback() {
            override fun onScanResult(callbackType: Int, result: ScanResult) {
                if (scanCallback !== this) return
                stopScan()
                beginConnection(result.device, deadline)
            }

            override fun onScanFailed(errorCode: Int) {
                if (scanCallback === this) fail("设备蓝牙扫描失败：$errorCode", closeGatt = false)
            }
        }
        scanCallback = callback
        updateState(DeviceBleState.SCANNING, "正在搜索设备蓝牙")
        mainHandler.postDelayed(scanTimeout, SCAN_TIMEOUT_MS)
        try {
            scanner.startScan(listOf(filter), settings, callback)
        } catch (_: IllegalStateException) {
            fail("设备蓝牙扫描无法启动，请确认手机蓝牙已开启", closeGatt = false)
        } catch (_: SecurityException) {
            fail("未授予蓝牙扫描权限", closeGatt = false)
        }
    }

    @SuppressLint("MissingPermission")
    fun connect(mac: String) {
        quietConnection = false
        connectSavedDevice(mac)
    }

    @SuppressLint("MissingPermission")
    fun autoConnect() {
        quietConnection = true
        val adapter = (context.getSystemService(Context.BLUETOOTH_SERVICE) as BluetoothManager).adapter
        if (adapter?.isEnabled != true || !hasPermissions(context)) {
            updateState(DeviceBleState.DISCONNECTED, null)
            return
        }
        start()
    }

    private fun connectSavedDevice(mac: String) {
        if (state == DeviceBleState.CONNECTING || state == DeviceBleState.CONNECTED) return
        val adapter = (context.getSystemService(Context.BLUETOOTH_SERVICE) as BluetoothManager).adapter
        val device = runCatching { adapter?.getRemoteDevice(mac) }.getOrNull()
        if (device == null) return updateState(DeviceBleState.ERROR, "蓝牙设备地址无效")
        stopScan()
        beginConnection(device)
    }

    private fun beginConnection(device: BluetoothDevice, deadline: Long = SystemClock.uptimeMillis() + CONNECTION_TIMEOUT_MS) {
        clearGatt()
        address = device.address
        updateState(DeviceBleState.CONNECTING, "正在连接设备蓝牙")
        // 回调和配对广播共用主线程，旧连接的回调不能覆盖重试状态。
        gatt = try {
            device.connectGatt(context, false, gattCallback, BluetoothDevice.TRANSPORT_LE,
                BluetoothDevice.PHY_LE_1M_MASK, mainHandler)
        } catch (_: SecurityException) {
            fail("未授予蓝牙连接权限")
            return
        }
        if (gatt == null) {
            fail("无法连接设备蓝牙，请确认手机蓝牙已开启")
            return
        }
        mainHandler.postAtTime(connectionTimeout, deadline)
    }

    override fun request(method: String, path: String, body: JSONObject?): String = synchronized(requestLock) {
        check(connected) { "设备蓝牙未连接" }
        val id = requestIds.getAndIncrement()
        val envelope = JSONObject().put("v", PROTOCOL_VERSION).put("id", id).put("method", method).put("path", path)
            .put("body", body ?: JSONObject.NULL)
        val payload = envelope.toString().toByteArray(Charsets.UTF_8)
        exchange(id, payload)
    }

    fun sendMusic(packet: ByteArray) = synchronized(requestLock) {
        check(connected) { "设备蓝牙未连接" }
        require(packet.size <= MAX_REQUEST_BYTES - Int.SIZE_BYTES)
        val id = requestIds.getAndIncrement()
        val payload = java.nio.ByteBuffer.allocate(Int.SIZE_BYTES + packet.size)
            .order(java.nio.ByteOrder.LITTLE_ENDIAN)
            .putInt(id).put(packet).array()
        exchange(id, payload, music = true)
    }

    private fun exchange(id: Int, payload: ByteArray, music: Boolean = false): String {
        val responseWait = CountDownLatch(1)
        assembler.reset()
        pendingResponse = null
        pendingFailure = null
        responseLatch = responseWait
        return try {
            bleRequestFragments(payload, mtu, music).forEach(::writeFragment)
            if (!responseWait.await(REQUEST_TIMEOUT_SECONDS, TimeUnit.SECONDS)) {
                fail("设备 BLE 请求超时")
                throw IOException("设备 BLE 请求超时")
            }
            pendingFailure?.let { throw it }
            val response = pendingResponse ?: throw IOException("设备 BLE 响应缺失")
            if (response.optInt("id", -1) != id) throw IOException("设备 BLE 响应编号不匹配")
            val status = response.optInt("status", 500)
            val responseBody = response.opt("body")
            val text = when (responseBody) {
                null, JSONObject.NULL -> ""
                is JSONObject, is JSONArray -> responseBody.toString()
                else -> responseBody.toString()
            }
            if (status !in 200..299) throw IOException("设备返回 BLE $status${text.takeIf { it.isNotBlank() }?.let { ": $it" }.orEmpty()}")
            text
        } catch (error: IllegalArgumentException) {
            fail("设备 BLE 协议错误：${error.message}")
            throw IOException(error.message, error)
        } finally {
            writeLatch = null
            responseLatch = null
        }
    }

    fun close() {
        stopScan()
        releasePending(IOException("设备蓝牙会话已关闭"))
        clearGatt()
        runCatching { context.unregisterReceiver(bondReceiver) }
        updateState(DeviceBleState.DISCONNECTED, null)
    }

    private fun writeFragment(fragment: ByteArray) {
        val currentGatt = gatt ?: throw IOException("设备蓝牙未连接")
        val characteristic = requestCharacteristic ?: throw IOException("设备 BLE 请求特征缺失")
        val latch = CountDownLatch(1)
        writeLatch = latch
        val started = if (Build.VERSION.SDK_INT >= 33) {
            currentGatt.writeCharacteristic(characteristic, fragment, BluetoothGattCharacteristic.WRITE_TYPE_DEFAULT) == BluetoothGatt.GATT_SUCCESS
        } else {
            @Suppress("DEPRECATION")
            characteristic.writeType = BluetoothGattCharacteristic.WRITE_TYPE_DEFAULT
            @Suppress("DEPRECATION")
            characteristic.value = fragment
            @Suppress("DEPRECATION") currentGatt.writeCharacteristic(characteristic)
        }
        if (!started || !latch.await(WRITE_TIMEOUT_SECONDS, TimeUnit.SECONDS)) throw IOException("设备 BLE 分片写入超时")
        pendingFailure?.let { throw it }
    }

    private fun acceptResponse(value: ByteArray) {
        try {
            val complete = assembler.accept(value) ?: return
            pendingResponse = JSONObject(String(complete, Charsets.UTF_8))
            responseLatch?.countDown()
        } catch (error: Exception) {
            fail("设备 BLE 协议错误：${error.message}")
        }
    }

    private fun fail(message: String, closeGatt: Boolean = true) {
        stopScan()
        if (closeGatt) clearGatt()
        releasePending(IOException(message))
        updateState(DeviceBleState.ERROR, message)
    }

    private fun releasePending(error: Throwable) {
        pendingFailure = error
        writeLatch?.countDown()
        responseLatch?.countDown()
    }

    private fun stopScan() {
        mainHandler.removeCallbacks(scanTimeout)
        val callback = scanCallback ?: return
        scanCallback = null
        runCatching {
            val manager = context.getSystemService(Context.BLUETOOTH_SERVICE) as BluetoothManager
            manager.adapter?.bluetoothLeScanner?.stopScan(callback)
        }
    }

    private fun clearGatt() {
        mainHandler.removeCallbacks(connectionTimeout)
        val current = gatt
        gatt = null
        requestCharacteristic = null
        responseCharacteristic = null
        serviceDiscoveryScheduled = false
        notificationRetryCount = 0
        mtu = DEFAULT_MTU
        assembler.reset()
        runCatching { current?.disconnect() }
        runCatching { current?.close() }
    }

    private fun updateState(value: DeviceBleState, detail: String?) {
        if (value != DeviceBleState.CONNECTING) mainHandler.removeCallbacks(connectionTimeout)
        val next = DeviceBleStatus(value, detail)
        status = next
        val visibleDetail = if (quietConnection && value != DeviceBleState.CONNECTED) null else detail
        mainHandler.post { if (status === next) onStateChanged(value, visibleDetail) }
    }

    private fun discoverServicesWhenEncrypted() {
        val currentGatt = gatt ?: return
        if (serviceDiscoveryScheduled) return
        serviceDiscoveryScheduled = true
        mainHandler.postDelayed({
            if (gatt === currentGatt && state == DeviceBleState.CONNECTING && !currentGatt.discoverServices()) {
                fail("无法开始发现设备 BLE 服务")
            }
        }, SERVICE_DISCOVERY_DELAY_MS)
    }

    companion object {
        internal const val PROTOCOL_VERSION = 1
        internal const val MAX_REQUEST_BYTES = 512
        internal const val MAX_RESPONSE_BYTES = 8192
        private const val DEFAULT_MTU = 23
        private const val MAX_MTU = 517
        private const val PANEL_NAME = "ESP32 BMS GPS"
        private const val SCAN_TIMEOUT_MS = 10_000L
        // 扫描和 GATT 建连共用时限，为 Dashboard 的 20 秒轮询留出余量。
        private const val CONNECTION_TIMEOUT_MS = 19_000L
        private const val WRITE_TIMEOUT_SECONDS = 4L
        private const val REQUEST_TIMEOUT_SECONDS = 10L
        private const val SERVICE_DISCOVERY_DELAY_MS = 300L
        private const val NOTIFICATION_RETRY_DELAY_MS = 300L
        private const val MAX_NOTIFICATION_RETRIES = 2
        val SERVICE_UUID: UUID = UUID.fromString("4f91e100-23b2-4ee7-9f9a-86d1093f0a01")
        val REQUEST_UUID: UUID = UUID.fromString("4f91e100-23b2-4ee7-9f9a-86d1093f0a02")
        val RESPONSE_UUID: UUID = UUID.fromString("4f91e100-23b2-4ee7-9f9a-86d1093f0a03")
        val CCCD_UUID: UUID = UUID.fromString("00002902-0000-1000-8000-00805f9b34fb")

        fun permissions(): Array<String> = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
            arrayOf(Manifest.permission.BLUETOOTH_SCAN, Manifest.permission.BLUETOOTH_CONNECT)
        } else {
            arrayOf(Manifest.permission.ACCESS_FINE_LOCATION)
        }

        fun hasPermissions(context: Context) = permissions().all {
            context.checkSelfPermission(it) == PackageManager.PERMISSION_GRANTED
        }
    }
}

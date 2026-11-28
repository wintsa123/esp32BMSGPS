package com.fuckingbms.cast

import org.junit.Assert.assertEquals
import org.junit.Assert.assertThrows
import org.junit.Test

class CastCapabilitiesTest {
    @Test fun parsesDeviceCapabilitiesAndChoosesLogicalDirection() {
        val info = CastInfo.parse(
            """
                {
                  "protocol_version": 4,
                  "physical_width": 320,
                  "physical_height": 480,
                  "codec": "jpeg",
                  "jpeg_quality": 80,
                  "target_fps": 20,
                  "max_frame_bytes": 262144,
                  "orientations": [
                    {"rotation": 0, "width": 320, "height": 480},
                    {"rotation": 1, "width": 480, "height": 320}
                  ],
                  "active": false
                }
            """.trimIndent(),
        )

        assertEquals(CastTarget(1, 480, 320), info.targetForPanelRotation(1))
        assertEquals(CastTarget(0, 320, 480), info.targetForPanelRotation(0))
        assertEquals(80, info.jpegQuality)
        assertEquals(CastProtocol.DEFAULT_JPEG_QUALITY, info.jpegQuality)
        assertEquals(262_144, info.maxFrameBytes)
        assertEquals(1, info.sendWindow)
        assertEquals(20, info.captureFps)
        assertEquals(CastTarget(1, 480, 320), info.mediaTarget(info.targetForPanelRotation(1)))
    }

    @Test fun choosesPipelineSizeForRotationAndPreservesPanelCoordinates() {
        val info = CastInfo.parse(
            validJson()
                .replace("\"target_fps\": 20,", "\"target_fps\": 20, \"pipeline_frames\": 4, \"pipeline_fps\": 35,")
                .replace("\"height\": 480}", "\"height\": 480, \"pipeline_frame_width\": 160, \"pipeline_frame_height\": 240}")
                .replace("\"height\": 320}", "\"height\": 320, \"pipeline_frame_width\": 240, \"pipeline_frame_height\": 160}"),
        )
        val portrait = info.targetForPanelRotation(0)
        val landscape = info.targetForPanelRotation(1)
        assertEquals(4, info.sendWindow)
        assertEquals(35, info.captureFps)
        assertEquals(20, info.targetFps)
        assertEquals(320 to 480, portrait.width to portrait.height)
        assertEquals(480 to 320, landscape.width to landscape.height)
        assertEquals(CastTarget(0, 160, 240), info.mediaTarget(portrait))
        assertEquals(CastTarget(1, 240, 160), info.mediaTarget(landscape))
        assertEquals(160 to 356, captureSizeFor(1080, 2400, info.mediaTarget(portrait)))
    }

    @Test fun usesAllConfiguredPanelDirectionsWithNativeAndReducedFrames() {
        val info = CastInfo.parse(validJson()).let { original ->
            original.copy(pipelineFrames = 4, pipelineFps = 35, orientations = original.orientations.map {
                it.copy(pipelineFrameWidth = it.width / 2, pipelineFrameHeight = it.height / 2)
            })
        }
        val names = listOf("portrait", "landscape", "inverted_portrait", "inverted_landscape")
        for ((rotation, name) in names.withIndex()) {
            val panel = info.targetForPanelRotation(parseCastPanelRotation("""{"display_rotation":"$name"}"""))
            val (width, height) = if (rotation % 2 == 0) 320 to 480 else 480 to 320
            assertEquals(CastTarget(rotation, width, height, width / 2, height / 2), panel)
            assertEquals(CastTarget(rotation, width / 2, height / 2), CastOptions().profile(info).mediaTarget(panel))
            assertEquals(panel, CastOptions(resolution = "native").profile(info).mediaTarget(panel))
        }
        assertThrows(IllegalStateException::class.java) { parseCastPanelRotation("""{"display_rotation":"unknown"}""") }
        assertThrows(IllegalStateException::class.java) { parseCastPanelRotation("{}") }
    }

    @Test fun requiresBothPipelineFieldsAndClampsAdvertisedLimits() {
        val legacy = CastInfo.parse(validJson())
        val panel = legacy.targetForPanelRotation(1).copy(pipelineFrameWidth = 240, pipelineFrameHeight = 160)
        for (partial in listOf(legacy.copy(pipelineFrames = 4), legacy.copy(pipelineFps = 35))) {
            assertEquals(1, partial.sendWindow)
            assertEquals(20, partial.captureFps)
            assertEquals(panel, partial.mediaTarget(panel))
        }
        val pipeline = legacy.copy(pipelineFrames = 99, pipelineFps = 120)
        assertEquals(4, pipeline.sendWindow)
        assertEquals(35, pipeline.captureFps)
        assertEquals(CastTarget(1, 240, 160), pipeline.mediaTarget(panel))
        val missingDimension = panel.copy(pipelineFrameHeight = null)
        val reversedDimensions = panel.copy(pipelineFrameWidth = 160, pipelineFrameHeight = 240)
        val oversized = panel.copy(pipelineFrameWidth = 481)
        for (invalid in listOf(missingDimension, reversedDimensions, oversized)) {
            assertEquals(invalid, pipeline.mediaTarget(invalid))
        }
    }

    @Test fun profilesPreferAdvertisedReducedSizesAndThirtyFiveFpsByDefault() {
        val info = CastInfo.parse(validJson()).let { original ->
            original.copy(pipelineFrames = 4, pipelineFps = 35, orientations = original.orientations.map {
                it.copy(pipelineFrameWidth = it.width / 2, pipelineFrameHeight = it.height / 2)
            })
        }
        val auto = CastOptions().profile(info)
        assertEquals(35, auto.captureFps)
        assertEquals(listOf(160 to 240, 240 to 160), auto.mediaTargets.map { it.width to it.height })
        assertEquals(2_100, auto.targetKbps)
        assertEquals(7_500, auto.averageFrameBytes)
        val manual = CastOptions.parse("""{"resolution":"native","fps":30,"bitrateKbps":1500}""").profile(info)
        assertEquals(30, manual.captureFps)
        assertEquals(listOf(320 to 480, 480 to 320), manual.mediaTargets.map { it.width to it.height })
        assertEquals(1_500, manual.targetKbps)
        assertEquals(6_250, manual.averageFrameBytes)
    }

    @Test fun profilesClampSettingsToCurrentCapabilitiesAndKeepLegacyResolution() {
        val info = CastInfo.parse(validJson()).copy(maxFrameBytes = 5_000)
        val profile = CastOptions(resolution = "reduced", fps = 35, bitrateKbps = 8_000).profile(info)
        assertEquals(20, profile.captureFps)
        assertEquals(0, CastOptions().profile(info).targetKbps)
        assertEquals(info.orientations, profile.mediaTargets)
        assertEquals(800, profile.targetKbps)
        assertEquals(5_000, profile.averageFrameBytes)
        assertEquals(CastOptions(), CastOptions.parse("{"))
    }

    @Test fun captureSizeCoversTargetAtSourceAspectRatio() {
        assertEquals(712 to 320, captureSizeFor(2400, 1080, CastTarget(1, 480, 320)))
        assertEquals(320 to 712, captureSizeFor(1080, 2400, CastTarget(0, 320, 480)))
        assertEquals(270 to 480, captureSizeFor(1080, 1920, CastTarget(0, 270, 480)))
        assertEquals(320 to 712, captureSizeFor(1080, 2400, CastTarget(3, 480, 320)))
        assertEquals(712 to 320, captureSizeFor(2400, 1080, CastTarget(2, 320, 480)))
    }

    @Test fun rejectsV3Capabilities() {
        assertThrows(IllegalArgumentException::class.java) {
            CastInfo.parse(validJson().replace("\"protocol_version\": 4", "\"protocol_version\": 3"))
        }
    }

    @Test fun rejectsNonJpegV4Capabilities() {
        assertThrows(IllegalArgumentException::class.java) {
            CastInfo.parse(validJson().replace("\"codec\": \"jpeg\"", "\"codec\": \"rgb565\""))
        }
    }

    private fun validJson() = """
        {
          "protocol_version": 4,
          "physical_width": 320,
          "physical_height": 480,
          "codec": "jpeg",
          "jpeg_quality": 80,
          "target_fps": 20,
          "max_frame_bytes": 262144,
          "orientations": [
            {"rotation": 0, "width": 320, "height": 480},
            {"rotation": 1, "width": 480, "height": 320}
          ]
        }
    """.trimIndent()
}

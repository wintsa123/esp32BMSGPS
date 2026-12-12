#include "esp_bms_ctrl_apt_auto.h"
#include "esp_bms_ctrl_apt_a8.h"

#include <assert.h>
#include <string.h>

int main(void)
{
    static const uint8_t expected[][3] = {
        { 0xFDU, 0x48U, 0x55U }, { 0xFDU, 0x48U, 0x60U },
        { 0xFDU, 0x48U, 0x56U },
    };
    uint8_t frame[ESP_BMS_CTRL_FRAME_MAX_LEN] = { 0 };
    size_t frame_len = 0U;
    esp_bms_ctrl_telemetry_t telemetry = { 0 };

    esp_bms_ctrl_apt_auto_reset();
    assert(esp_bms_ctrl_apt_auto_build_start(1U, frame, &frame_len));
    assert(frame_len == 3U && memcmp(frame, expected[0], 3U) == 0);
    for (uint16_t step = 1U; step <= 3U; ++step) {
        assert(esp_bms_ctrl_apt_auto_build_poll(step, 0U, frame, &frame_len));
        assert(frame_len == 3U && memcmp(frame, expected[step - 1U], 3U) == 0);
    }

    static const uint8_t response[32] = {
        0xDFU, 0x01U, 0x50U, 0x14U, 0xFAU, 0U, 0xB8U, 0x0BU, 0x28U, 0U, 0U, 0U, 0x0FU,
        0U, 0U, 0U, 0U, 0U, 0U, 0x02U, 0U, 0U, 0U, 0U, 0U, 0U, 0U, 0U, 0U, 0U, 0x05U, 0xDAU,
    };
    assert(esp_bms_ctrl_apt_auto_feed(response, sizeof(response)));
    esp_bms_ctrl_apt_auto_telemetry(&telemetry);
    assert(telemetry.voltage_valid && telemetry.voltage_deci_v == 520U);
    assert(esp_bms_ctrl_apt_auto_build_poll(8U, 0U, frame, &frame_len));
    assert(frame_len == 3U && memcmp(frame, expected[2], 3U) == 0);

    static const uint8_t a8_response[] = {
        0xA8U, 0x02U, 0x01U, 0x24U, 0x01U, 0x1FU, 0x08U, 0x02U, 0xFAU, 0x00U, 0xB8U, 0x0BU, 0x41U,
        0x4BU, 0x90U, 0x01U, 0x80U, 0x00U, 0x23U, 0x01U, 0x00U, 0x04U, 0x00U, 0x00U, 0x00U, 0x64U,
        0x00U, 0x62U, 0x00U, 0x00U, 0x00U, 0x0CU, 0x00U, 0x00U, 0x00U, 0xDCU, 0x05U, 0xCDU, 0xD1U,
    };
    static const uint8_t a8_request[] = { 0xA8U, 0x02U, 0x01U, 0x24U, 0x01U, 0x1BU, 0x8CU, 0x95U };
    esp_bms_ctrl_apt_auto_reset();
    assert(esp_bms_ctrl_apt_auto_feed(a8_response, sizeof(a8_response)));
    esp_bms_ctrl_apt_auto_telemetry(&telemetry);
    assert(telemetry.voltage_valid && telemetry.voltage_deci_v == 520U);
    assert(esp_bms_ctrl_apt_auto_build_poll(3U, 0U, frame, &frame_len));
    assert(frame_len == sizeof(a8_request) && memcmp(frame, a8_request, frame_len) == 0);
    return 0;
}

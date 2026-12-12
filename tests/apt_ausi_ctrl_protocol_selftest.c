#include "esp_bms_ctrl_apt_ausi.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

static const uint8_t realtime_frame[32] = {
    0xDFU, 0x01U, 0x50U, 0x14U, 0xFAU, 0U, 0xB8U, 0x0BU, 0x28U, 0U, 0U, 0U, 0x0FU,
    0U, 0U, 0U, 0U, 0U, 0U, 0x02U, 0U, 0U, 0U, 0U, 0U, 0U, 0U, 0U, 0U, 0U, 0x05U, 0xDAU,
};

static void assert_request(const uint8_t *expected, uint8_t attempt)
{
    uint8_t frame[ESP_BMS_CTRL_FRAME_MAX_LEN] = { 0 };
    size_t frame_len = 0U;

    assert(esp_bms_ctrl_apt_ausi_build_start(attempt, frame, &frame_len));
    assert(frame_len == 3U);
    assert(memcmp(frame, expected, frame_len) == 0);
    assert(esp_bms_ctrl_apt_ausi_build_poll(0U, 0U, frame, &frame_len));
    assert(frame_len == 3U);
    assert(memcmp(frame, expected, frame_len) == 0);
}

int main(void)
{
    static const uint8_t request_ausi[] = { 0xFDU, 0x48U, 0x56U };
    static const uint8_t request_v5[] = { 0xFDU, 0x48U, 0x55U };
    static const uint8_t request_v6[] = { 0xFDU, 0x48U, 0x60U };
    uint8_t frame[ESP_BMS_CTRL_FRAME_MAX_LEN] = { 0 };
    size_t frame_len = 0U;
    esp_bms_ctrl_telemetry_t telemetry = { 0 };

    esp_bms_ctrl_apt_ausi_reset();
    assert_request(request_ausi, 0U);
    assert_request(request_v5, 1U);
    assert_request(request_v6, 2U);
    assert_request(request_ausi, 3U);

    esp_bms_ctrl_apt_ausi_reset();
    assert(esp_bms_ctrl_apt_ausi_build_start(0U, frame, &frame_len));
    assert(esp_bms_ctrl_apt_ausi_feed(realtime_frame, sizeof(realtime_frame)));
    esp_bms_ctrl_apt_ausi_telemetry(&telemetry);
    assert(telemetry.voltage_valid && telemetry.voltage_deci_v == 520U);
    assert(telemetry.current_valid && telemetry.current_centi_a == 2500);
    assert(telemetry.rpm_valid && telemetry.rpm == 3000U);

    printf("apt_ausi ctrl protocol selftest OK\n");
    return 0;
}

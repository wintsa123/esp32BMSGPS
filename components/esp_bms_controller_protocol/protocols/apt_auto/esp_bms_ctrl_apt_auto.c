#include "esp_bms_ctrl_apt_auto.h"

#include <string.h>

typedef enum {
    APT_AUTO_PROBING,
    APT_AUTO_A8,
    APT_AUTO_LEGACY,
} apt_auto_mode_t;

static apt_auto_mode_t s_mode;

void esp_bms_ctrl_apt_auto_reset(void)
{
    s_mode = APT_AUTO_PROBING;
    esp_bms_ctrl_apt_a8_reset();
    esp_bms_ctrl_apt_legacy_reset();
}

static bool copy_request(const uint8_t *request, size_t length, uint8_t *out, size_t *out_len)
{
    if (!out || !out_len) {
        return false;
    }
    memcpy(out, request, length);
    *out_len = length;
    return true;
}

bool esp_bms_ctrl_apt_auto_build_start(uint8_t attempt, uint8_t *out, size_t *out_len)
{
    static const uint8_t apt_v5[] = { 0xFDU, 0x48U, 0x55U };
    static const uint8_t apt_v6[] = { 0xFDU, 0x48U, 0x60U };
    static const uint8_t apt_ausi[] = { 0xFDU, 0x48U, 0x56U };
    if ((attempt & 3U) == 0U) {
        return esp_bms_ctrl_apt_a8_build_start(attempt, out, out_len);
    }
    if ((attempt & 3U) == 1U) {
        return copy_request(apt_v5, sizeof(apt_v5), out, out_len);
    }
    if ((attempt & 3U) == 2U) {
        return copy_request(apt_v6, sizeof(apt_v6), out, out_len);
    }
    return copy_request(apt_ausi, sizeof(apt_ausi), out, out_len);
}

bool esp_bms_ctrl_apt_auto_build_poll(uint16_t step, uint32_t elapsed_ms,
                                      uint8_t *out, size_t *out_len)
{
    static const uint8_t requests[][3] = {
        { 0xA8U, 0x02U, 0x01U },
        { 0xFDU, 0x48U, 0x55U },
        { 0xFDU, 0x48U, 0x60U },
        { 0xFDU, 0x48U, 0x56U },
    };
    (void)elapsed_ms;
    if (!out || !out_len) {
        return false;
    }
    if (s_mode == APT_AUTO_A8) {
        return esp_bms_ctrl_apt_a8_build_poll(step, elapsed_ms, out, out_len);
    }
    if (s_mode == APT_AUTO_LEGACY) {
        static const uint8_t legacy_requests[][3] = {
            { 0xFDU, 0x48U, 0x55U }, { 0xFDU, 0x48U, 0x60U }, { 0xFDU, 0x48U, 0x56U },
        };
        return copy_request(legacy_requests[step % 3U], 3U, out, out_len);
    }
    const uint8_t index = (uint8_t)(step % 4U);
    if (index == 0U) {
        return esp_bms_ctrl_apt_a8_build_poll(step, elapsed_ms, out, out_len);
    }
    return copy_request(requests[index], sizeof(requests[index]), out, out_len);
}

bool esp_bms_ctrl_apt_auto_feed(const uint8_t *chunk, size_t len)
{
    if (s_mode == APT_AUTO_A8) {
        return esp_bms_ctrl_apt_a8_feed(chunk, len);
    }
    if (s_mode == APT_AUTO_LEGACY) {
        return esp_bms_ctrl_apt_legacy_feed(chunk, len);
    }
    if (esp_bms_ctrl_apt_a8_feed(chunk, len)) {
        s_mode = APT_AUTO_A8;
        return true;
    }
    if (esp_bms_ctrl_apt_legacy_feed(chunk, len)) {
        s_mode = APT_AUTO_LEGACY;
        return true;
    }
    return false;
}

void esp_bms_ctrl_apt_auto_telemetry(esp_bms_ctrl_telemetry_t *out)
{
    if (s_mode == APT_AUTO_A8) {
        esp_bms_ctrl_apt_a8_telemetry(out);
    } else {
        esp_bms_ctrl_apt_legacy_telemetry(out);
    }
}

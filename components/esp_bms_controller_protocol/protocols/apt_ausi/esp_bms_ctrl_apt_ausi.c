#include "esp_bms_ctrl_apt_ausi.h"

#include "../apt_legacy/esp_bms_ctrl_apt_legacy.h"

#include <string.h>

static const uint8_t APT_AUSI_REQUESTS[][3] = {
    { 0xFDU, 0x48U, 0x56U },
    { 0xFDU, 0x48U, 0x55U },
    { 0xFDU, 0x48U, 0x60U },
};

/* AUSI uses the shared 32-byte APT telemetry frame and starts with its FD 48 56 query. */
static uint8_t s_request_index;

static bool copy_request(uint8_t index, uint8_t *out, size_t *out_len)
{
    if (!out || !out_len) {
        return false;
    }
    memcpy(out, APT_AUSI_REQUESTS[index], sizeof(APT_AUSI_REQUESTS[index]));
    *out_len = sizeof(APT_AUSI_REQUESTS[index]);
    return true;
}

void esp_bms_ctrl_apt_ausi_reset(void)
{
    s_request_index = 0U;
    esp_bms_ctrl_apt_legacy_reset();
}

bool esp_bms_ctrl_apt_ausi_build_start(uint8_t attempt, uint8_t *out, size_t *out_len)
{
    s_request_index = (uint8_t)(attempt % (sizeof(APT_AUSI_REQUESTS) / sizeof(APT_AUSI_REQUESTS[0])));
    return copy_request(s_request_index, out, out_len);
}

bool esp_bms_ctrl_apt_ausi_build_poll(uint16_t step, uint32_t elapsed_ms,
                                     uint8_t *out, size_t *out_len)
{
    (void)step;
    (void)elapsed_ms;
    return copy_request(s_request_index, out, out_len);
}

bool esp_bms_ctrl_apt_ausi_feed(const uint8_t *chunk, size_t len)
{
    return esp_bms_ctrl_apt_legacy_feed(chunk, len);
}

void esp_bms_ctrl_apt_ausi_telemetry(esp_bms_ctrl_telemetry_t *out)
{
    esp_bms_ctrl_apt_legacy_telemetry(out);
}

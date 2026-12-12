#pragma once

#include "../apt_a8/esp_bms_ctrl_apt_a8.h"
#include "../apt_legacy/esp_bms_ctrl_apt_legacy.h"

void esp_bms_ctrl_apt_auto_reset(void);
bool esp_bms_ctrl_apt_auto_build_start(uint8_t attempt, uint8_t *out, size_t *out_len);
bool esp_bms_ctrl_apt_auto_build_poll(uint16_t step, uint32_t elapsed_ms,
                                      uint8_t *out, size_t *out_len);
bool esp_bms_ctrl_apt_auto_feed(const uint8_t *chunk, size_t len);
void esp_bms_ctrl_apt_auto_telemetry(esp_bms_ctrl_telemetry_t *out);

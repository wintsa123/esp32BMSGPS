#pragma once

#include "esp_bms_controller_protocol.h"

void esp_bms_ctrl_apt_ausi_reset(void);
bool esp_bms_ctrl_apt_ausi_build_start(uint8_t attempt, uint8_t *out, size_t *out_len);
bool esp_bms_ctrl_apt_ausi_build_poll(uint16_t step, uint32_t elapsed_ms,
                                     uint8_t *out, size_t *out_len);
bool esp_bms_ctrl_apt_ausi_feed(const uint8_t *chunk, size_t len);
void esp_bms_ctrl_apt_ausi_telemetry(esp_bms_ctrl_telemetry_t *out);

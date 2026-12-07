#pragma once

#include <psa/crypto.h>

#include "../esp_bms_bms_protocol.h"

#define ESP_BMS_DL_HANDSHAKE_LEN 79U
#define ESP_BMS_DL_MAX_WIRE_LEN 160U

typedef struct {
    psa_key_id_t private_key;
    psa_key_id_t aes_key;
    uint8_t iv[16];
    uint16_t serial;
    int64_t deadline_us;
    size_t received;
    uint8_t response[ESP_BMS_DL_MAX_WIRE_LEN];
} esp_bms_dl_session_t;

void esp_bms_dl_reset(esp_bms_dl_session_t *session);
size_t esp_bms_dl_request(esp_bms_dl_session_t *session, int64_t now_us,
                          uint8_t request[ESP_BMS_DL_HANDSHAKE_LEN]);
bool esp_bms_dl_feed(esp_bms_dl_session_t *session, int64_t now_us,
                     const uint8_t *chunk, size_t length, esp_bms_bms_telemetry_t *telemetry);

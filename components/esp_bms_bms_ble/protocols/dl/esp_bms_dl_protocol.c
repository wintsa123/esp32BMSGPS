#include "esp_bms_dl_protocol.h"

#include <string.h>

#include "mbedtls/platform_util.h"

/* Wire format cross-checked against CarWithin and NinebotEnhance 2eb54bb. */
enum {
    DL_KEY = 0x00,
    DL_READ = 0x17,
    DL_HEADER = 13,
    DL_OVERHEAD = DL_HEADER + 2,
    DL_PUBLIC_KEY = 64,
    DL_MAX_PAYLOAD = 142,
    DL_BLOCK = 16,
    DL_REPLY_TIMEOUT_US = 3000000,
};

static uint16_t dl_le16(const uint8_t *bytes)
{
    return (uint16_t)(bytes[0] | ((uint16_t)bytes[1] << 8U));
}

static uint32_t dl_le32(const uint8_t *bytes)
{
    return dl_le16(bytes) | ((uint32_t)dl_le16(bytes + 2) << 16U);
}

static void dl_put_le16(uint8_t *bytes, uint16_t value)
{
    bytes[0] = (uint8_t)value;
    bytes[1] = (uint8_t)(value >> 8U);
}

static uint16_t dl_checksum(const uint8_t *bytes, size_t length)
{
    uint16_t sum = 0U;
    for (size_t i = 0U; i < length; ++i) {
        sum += bytes[i];
    }
    return sum;
}

static bool dl_cbc(const esp_bms_dl_session_t *session, bool encrypt,
                   const uint8_t *input, size_t length, uint8_t *output)
{
    psa_cipher_operation_t operation = PSA_CIPHER_OPERATION_INIT;
    psa_status_t status = encrypt
        ? psa_cipher_encrypt_setup(&operation, session->aes_key, PSA_ALG_CBC_NO_PADDING)
        : psa_cipher_decrypt_setup(&operation, session->aes_key, PSA_ALG_CBC_NO_PADDING);
    size_t written = 0U;
    size_t tail = 0U;
    if (status == PSA_SUCCESS) {
        status = psa_cipher_set_iv(&operation, session->iv, sizeof(session->iv));
    }
    if (status == PSA_SUCCESS) {
        status = psa_cipher_update(&operation, input, length, output, length, &written);
    }
    if (status == PSA_SUCCESS) {
        status = psa_cipher_finish(&operation, output + written, length - written, &tail);
    }
    (void)psa_cipher_abort(&operation);
    return status == PSA_SUCCESS && written + tail == length;
}

static bool dl_public_key(esp_bms_dl_session_t *session, uint8_t *output)
{
    if (psa_crypto_init() != PSA_SUCCESS) {
        return false;
    }
    if (session->private_key == 0U) {
        psa_key_attributes_t attributes = PSA_KEY_ATTRIBUTES_INIT;
        psa_set_key_type(&attributes, PSA_KEY_TYPE_ECC_KEY_PAIR(PSA_ECC_FAMILY_SECP_K1));
        psa_set_key_bits(&attributes, 256);
        psa_set_key_algorithm(&attributes, PSA_ALG_ECDH);
        psa_set_key_usage_flags(&attributes, PSA_KEY_USAGE_DERIVE);
        if (psa_generate_key(&attributes, &session->private_key) != PSA_SUCCESS) {
            return false;
        }
    }
    uint8_t point[DL_PUBLIC_KEY + 1];
    size_t length;
    if (psa_export_public_key(session->private_key, point, sizeof(point), &length) != PSA_SUCCESS ||
        length != sizeof(point) || point[0] != 4U) {
        return false;
    }
    memcpy(output, point + 1, DL_PUBLIC_KEY);
    return true;
}

static bool dl_accept_key(esp_bms_dl_session_t *session, const uint8_t *payload)
{
    uint8_t point[DL_PUBLIC_KEY + 1] = { 4U };
    uint8_t secret[32];
    size_t length;
    memcpy(point + 1, payload, DL_PUBLIC_KEY);
    psa_status_t status = psa_raw_key_agreement(PSA_ALG_ECDH, session->private_key,
                                               point, sizeof(point), secret, sizeof(secret), &length);
    if (status == PSA_SUCCESS && length == sizeof(secret)) {
        psa_key_attributes_t attributes = PSA_KEY_ATTRIBUTES_INIT;
        psa_set_key_type(&attributes, PSA_KEY_TYPE_AES);
        psa_set_key_algorithm(&attributes, PSA_ALG_CBC_NO_PADDING);
        psa_set_key_usage_flags(&attributes, PSA_KEY_USAGE_ENCRYPT | PSA_KEY_USAGE_DECRYPT);
        status = psa_import_key(&attributes, secret, DL_BLOCK, &session->aes_key);
        if (status == PSA_SUCCESS) {
            memcpy(session->iv, secret + DL_BLOCK, DL_BLOCK);
            (void)psa_destroy_key(session->private_key);
            session->private_key = 0U;
        }
    }
    mbedtls_platform_zeroize(secret, sizeof(secret));
    return session->aes_key != 0U;
}

void esp_bms_dl_reset(esp_bms_dl_session_t *session)
{
    if (session->private_key != 0U) {
        (void)psa_destroy_key(session->private_key);
    }
    if (session->aes_key != 0U) {
        (void)psa_destroy_key(session->aes_key);
    }
    mbedtls_platform_zeroize(session, sizeof(*session));
}

size_t esp_bms_dl_request(esp_bms_dl_session_t *session, int64_t now_us,
                          uint8_t request[ESP_BMS_DL_HANDSHAKE_LEN])
{
    if (now_us < session->deadline_us) {
        return 0U;
    }
    const bool encrypted = session->aes_key != 0U;
    uint8_t frame[ESP_BMS_DL_HANDSHAKE_LEN] = {
        0xA5U, 0x5AU, 0x00U, 0x40U, encrypted ? DL_READ : DL_KEY,
        0U, 0U, 1U, 0U, 1U, 0U,
    };
    const size_t length = encrypted ? DL_OVERHEAD : sizeof(frame);
    dl_put_le16(frame + 5, ++session->serial);
    dl_put_le16(frame + 11, (uint16_t)(length - DL_OVERHEAD));
    session->received = 0U;
    session->deadline_us = now_us + DL_REPLY_TIMEOUT_US;
    if (!encrypted && !dl_public_key(session, frame + DL_HEADER)) {
        return 0U;
    }
    dl_put_le16(frame + length - 2U, dl_checksum(frame, length - 2U));
    if (encrypted) {
        return dl_cbc(session, true, frame, DL_BLOCK, request) ? DL_BLOCK : 0U;
    }
    memcpy(request, frame, length);
    return length;
}

static bool dl_decode(const uint8_t *payload, size_t length, esp_bms_bms_telemetry_t *out)
{
    if (length < 46U) {
        return false;
    }
    bool named = length >= 78U && payload[0] >= 32U && payload[0] <= 126U;
    for (size_t i = 1U; named && i < 32U; ++i) {
        named = payload[i] == 0U || (payload[i] >= 32U && payload[i] <= 126U);
    }
    const size_t offset = length == DL_MAX_PAYLOAD || named ? 32U : 0U;
    const uint8_t *basic = payload + offset;
    const uint8_t cells = basic[1];
    const uint8_t sensors = basic[20];
    const uint16_t voltage = dl_le16(basic + 10);
    if (cells == 0U || cells > 32U || sensors > 9U || voltage > 6500U ||
        length < offset + 46U + (size_t)cells * 2U) {
        return false;
    }
    *out = (esp_bms_bms_telemetry_t) {
        .partial = true,
        .present_fields = ESP_BMS_BMS_FIELD_PACK_VOLTAGE | ESP_BMS_BMS_FIELD_CURRENT |
                          ESP_BMS_BMS_FIELD_TEMPERATURES,
        .pack_voltage_mv = voltage * 100U,
        .current_deci_amps = (int16_t)dl_le16(basic + 12),
        .soc_percent = dl_le16(basic + 18),
    };
    if (out->soc_percent <= 100U) {
        out->present_fields |= ESP_BMS_BMS_FIELD_SOC;
    }
    const uint32_t capacity = dl_le32(basic + 2);
    const uint32_t remaining = dl_le32(basic + 6);
    if (capacity <= UINT32_MAX / 100U) {
        out->total_capacity_mah = capacity * 100U;
        out->present_fields |= ESP_BMS_BMS_FIELD_TOTAL_CAPACITY;
    }
    if (remaining <= UINT32_MAX / 100U) {
        out->capacity_remaining_mah = remaining * 100U;
        out->present_fields |= ESP_BMS_BMS_FIELD_CAPACITY_REMAINING;
    }
    if (offset != 0U) {
        const uint32_t cycle_capacity = dl_le32(payload + 70);
        if (cycle_capacity <= UINT32_MAX / 100U) {
            out->total_cycle_mah = cycle_capacity * 100U;
            out->total_cycle_valid = true;
        }
    }
    for (size_t i = 0U; i < sensors && i < ESP_BMS_BMS_PROTOCOL_TEMP_MAX_COUNT; ++i) {
        const int8_t temp = (int8_t)basic[21U + i];
        out->temperature_valid[i] = temp >= -50 && temp <= 120;
        out->temperatures_celsius[i] = temp;
    }
    uint32_t sum = 0U;
    uint8_t valid = 0U;
    uint16_t minimum = UINT16_MAX;
    uint16_t maximum = 0U;
    for (size_t i = 0U; i < cells; ++i) {
        uint16_t mv = dl_le16(basic + 46U + i * 2U);
        if (mv > 10000U && mv != UINT16_MAX) {
            mv = (uint16_t)(((uint32_t)mv * 10U + 67U) / 134U);
        }
        if (mv >= 500U && mv <= 6000U) {
            minimum = mv < minimum ? mv : minimum;
            maximum = mv > maximum ? mv : maximum;
            sum += mv;
            ++valid;
        }
    }
    if (valid != 0U) {
        out->min_cell_voltage_mv = minimum;
        out->max_cell_voltage_mv = maximum;
        out->average_cell_voltage_mv = (uint16_t)(sum / valid);
        out->delta_cell_voltage_mv = maximum - minimum;
        out->present_fields |= ESP_BMS_BMS_FIELD_MIN_CELL | ESP_BMS_BMS_FIELD_MAX_CELL |
                               ESP_BMS_BMS_FIELD_AVERAGE_CELL | ESP_BMS_BMS_FIELD_DELTA_CELL;
    }
    if (offset != 0U && dl_le16(payload + 68) <= 5500U) {
        out->delta_cell_voltage_mv = dl_le16(payload + 68);
        out->present_fields |= ESP_BMS_BMS_FIELD_DELTA_CELL;
    }
    return true;
}

bool esp_bms_dl_feed(esp_bms_dl_session_t *session, int64_t now_us,
                     const uint8_t *chunk, size_t length, esp_bms_bms_telemetry_t *telemetry)
{
    static const uint8_t response_header[] = { 0x5AU, 0xA5U, 0x00U, 0x40U };
    const bool encrypted = session->aes_key != 0U;
    if (now_us >= session->deadline_us || (!encrypted && session->private_key == 0U)) {
        return false;
    }
    if (length > sizeof(session->response) - session->received) {
        session->received = 0U;
        return false;
    }
    memcpy(session->response + session->received, chunk, length);
    session->received += length;
    const size_t available = encrypted ? session->received / DL_BLOCK * DL_BLOCK : session->received;
    if (available < DL_HEADER) {
        return false;
    }
    uint8_t plain[ESP_BMS_DL_MAX_WIRE_LEN];
    const uint8_t *frame = session->response;
    if (encrypted) {
        if (!dl_cbc(session, false, frame, available, plain)) {
            session->received = 0U;
            return false;
        }
        frame = plain;
    }
    const uint16_t payload_len = dl_le16(frame + 11);
    if (memcmp(frame, response_header, sizeof(response_header)) != 0 ||
        frame[4] != (encrypted ? DL_READ : DL_KEY) || dl_le16(frame + 5) != session->serial ||
        dl_le16(frame + 7) != 1U || dl_le16(frame + 9) != 1U ||
        (encrypted ? payload_len < 46U || payload_len > DL_MAX_PAYLOAD : payload_len != DL_PUBLIC_KEY)) {
        session->received = 0U;
        return false;
    }
    const size_t frame_len = DL_OVERHEAD + payload_len;
    const size_t wire_len = encrypted ? (frame_len + DL_BLOCK - 1U) / DL_BLOCK * DL_BLOCK : frame_len;
    if (available < wire_len) {
        return false;
    }
    session->received = 0U;
    if (dl_le16(frame + frame_len - 2U) != dl_checksum(frame, frame_len - 2U)) {
        return false;
    }
    for (size_t i = frame_len; i < wire_len; ++i) {
        if (frame[i] != 0U) {
            return false;
        }
    }
    if (!encrypted) {
        if (dl_accept_key(session, frame + DL_HEADER)) {
            session->deadline_us = 0;
        }
        return false;
    }
    if (!dl_decode(frame + DL_HEADER, payload_len, telemetry)) {
        return false;
    }
    session->deadline_us = 0;
    return true;
}

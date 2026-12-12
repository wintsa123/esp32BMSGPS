#include "esp_bms_tianpower_protocol.h"

#include <string.h>

static uint16_t read_u16_be(const uint8_t *data, size_t offset)
{
    return (uint16_t)(((uint16_t)data[offset] << 8U) | data[offset + 1U]);
}

bool esp_bms_tianpower_poll_request(uint8_t poll_index, uint8_t out[4])
{
    if (!out) {
        return false;
    }
    out[0] = 0x55U;
    out[1] = 0x04U;
    out[2] = (poll_index & 1U) == 0U ? 0x83U : 0x84U;
    out[3] = 0xAAU;
    return true;
}

static bool decode_frame(const uint8_t *frame, esp_bms_bms_telemetry_t *telemetry)
{
    if (frame[0] != 0x55U || frame[1] != 0x14U || frame[19] != 0xAAU) {
        return false;
    }
    memset(telemetry, 0, sizeof(*telemetry));
    telemetry->partial = true;
    if (frame[2] == 0x83U) {
        const int16_t ambient_deci_c = (int16_t)read_u16_be(frame, 9U);
        const uint16_t soc = read_u16_be(frame, 3U);
        const uint16_t voltage_centi_v = read_u16_be(frame, 5U);
        if (soc > 100U || voltage_centi_v == 0U) {
            return false;
        }
        telemetry->present_fields = ESP_BMS_BMS_FIELD_SOC |
                                    ESP_BMS_BMS_FIELD_PACK_VOLTAGE |
                                    ESP_BMS_BMS_FIELD_CURRENT;
        telemetry->soc_percent = soc;
        telemetry->pack_voltage_mv = (uint32_t)voltage_centi_v * 10U;
        telemetry->current_deci_amps = (int16_t)((int16_t)read_u16_be(frame, 13U) / 10);
        if (ambient_deci_c >= -450 && ambient_deci_c <= 1300) {
            telemetry->present_fields |= ESP_BMS_BMS_FIELD_TEMPERATURES;
            telemetry->temperature_valid[0] = true;
            telemetry->temperatures_celsius[0] = (int16_t)(ambient_deci_c / 10);
        }
        const int16_t mosfet_deci_c = (int16_t)read_u16_be(frame, 11U);
        if (mosfet_deci_c >= -450 && mosfet_deci_c <= 1300) {
            telemetry->present_fields |= ESP_BMS_BMS_FIELD_TEMPERATURES;
            telemetry->temperature_valid[1] = true;
            telemetry->temperatures_celsius[1] = (int16_t)(mosfet_deci_c / 10);
        }
        return true;
    }
    if (frame[2] == 0x84U) {
        const uint8_t cell_count = frame[3] > ESP_BMS_BMS_PROTOCOL_CELL_MAX_COUNT
                                       ? ESP_BMS_BMS_PROTOCOL_CELL_MAX_COUNT : frame[3];
        const uint16_t design_mah = read_u16_be(frame, 5U);
        const uint16_t remaining_mah = read_u16_be(frame, 7U);
        if (cell_count == 0U || design_mah == 0U || remaining_mah > design_mah) {
            return false;
        }
        telemetry->present_fields = ESP_BMS_BMS_FIELD_TOTAL_CAPACITY |
                                    ESP_BMS_BMS_FIELD_CAPACITY_REMAINING;
        telemetry->total_capacity_mah = (uint32_t)design_mah * 10U;
        telemetry->capacity_remaining_mah = (uint32_t)remaining_mah * 10U;
        return true;
    }
    return false;
}

bool esp_bms_tianpower_feed(uint8_t *stream, size_t *stream_len, size_t stream_capacity,
                            const uint8_t *chunk, size_t chunk_len,
                            esp_bms_bms_telemetry_t *telemetry)
{
    if (!stream || !stream_len || !chunk || chunk_len == 0U || !telemetry ||
        chunk_len > stream_capacity || *stream_len > stream_capacity - chunk_len) {
        if (stream_len) {
            *stream_len = 0U;
        }
        return false;
    }
    memcpy(stream + *stream_len, chunk, chunk_len);
    *stream_len += chunk_len;
    while (*stream_len >= ESP_BMS_TIANPOWER_FRAME_LEN) {
        size_t start = 0U;
        while (start < *stream_len && stream[start] != 0x55U) {
            ++start;
        }
        if (start != 0U) {
            memmove(stream, stream + start, *stream_len - start);
            *stream_len -= start;
        }
        if (*stream_len < ESP_BMS_TIANPOWER_FRAME_LEN) {
            break;
        }
        if (decode_frame(stream, telemetry)) {
            memmove(stream, stream + ESP_BMS_TIANPOWER_FRAME_LEN,
                    *stream_len - ESP_BMS_TIANPOWER_FRAME_LEN);
            *stream_len -= ESP_BMS_TIANPOWER_FRAME_LEN;
            return true;
        }
        memmove(stream, stream + 1U, --*stream_len);
    }
    return false;
}

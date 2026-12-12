#include "tianpower/esp_bms_tianpower_protocol.h"

#include <assert.h>

int main(void)
{
    uint8_t request[4] = { 0 };
    assert(esp_bms_tianpower_poll_request(0U, request));
    assert(request[0] == 0x55U && request[1] == 0x04U && request[2] == 0x83U && request[3] == 0xAAU);
    assert(esp_bms_tianpower_poll_request(1U, request) && request[2] == 0x84U);

    const uint8_t status[20] = { 0x55U, 0x14U, 0x83U, 0U, 60U, 0x14U, 0x72U,
        0x01U, 0x18U, 0U, 0xE6U, 0U, 0xF0U, 0U, 0U, 0x30U, 0x30U, 0U, 100U, 0xAAU };
    const uint8_t capacity[20] = { 0x55U, 0x14U, 0x84U, 16U, 4U, 0x10U, 0x04U,
        0x08U, 0x59U, 0U, 1U, 0U, 0U, 0U, 0U, 0U, 0U, 0U, 0U, 0xAAU };
    uint8_t stream[64] = { 0 };
    size_t stream_len = 0U;
    esp_bms_bms_telemetry_t telemetry = { 0 };
    assert(!esp_bms_tianpower_feed(stream, &stream_len, sizeof(stream), status, 7U, &telemetry));
    assert(esp_bms_tianpower_feed(stream, &stream_len, sizeof(stream), status + 7U, 13U, &telemetry));
    assert(telemetry.partial && telemetry.soc_percent == 60U && telemetry.pack_voltage_mv == 52340U &&
           telemetry.current_deci_amps == 0 && telemetry.temperature_valid[0U] &&
           telemetry.temperatures_celsius[0U] == 23);
    assert(esp_bms_tianpower_feed(stream, &stream_len, sizeof(stream), capacity, sizeof(capacity), &telemetry));
    assert(telemetry.total_capacity_mah == 41000U && telemetry.capacity_remaining_mah == 21370U);
    return 0;
}

#include <assert.h>
#include <string.h>

#include "dl/esp_bms_dl_protocol.h"
#include "xiaoha/esp_bms_xiaoha_protocol.h"

static void put_le16(uint8_t *buffer, uint16_t value)
{
    buffer[0] = (uint8_t)value;
    buffer[1] = (uint8_t)(value >> 8U);
}

static size_t reply(uint8_t *buffer, uint8_t function, uint16_t serial,
                    const uint8_t *payload, uint16_t length)
{
    uint8_t header[] = { 0x5a, 0xa5, 0, 0x40, function, 0, 0, 1, 0, 1, 0, 0, 0 };
    put_le16(header + 5, serial);
    put_le16(header + 11, length);
    memcpy(buffer, header, sizeof(header));
    memcpy(buffer + sizeof(header), payload, length);
    const size_t checksum_offset = sizeof(header) + length;
    uint16_t checksum = 0;
    for (size_t i = 0; i < checksum_offset; ++i) {
        checksum += buffer[i];
    }
    put_le16(buffer + checksum_offset, checksum);
    return checksum_offset + 2U;
}

static void xiaoha_cases(void)
{
    uint16_t soc = 101;
    assert(esp_bms_xiaoha_advertised_soc((const uint8_t *)"hbb123soc000", 12, &soc) && soc == 0);
    assert(esp_bms_xiaoha_advertised_soc((const uint8_t *)"HBB1SOC100", 10, &soc) && soc == 100);
    assert(!esp_bms_xiaoha_advertised_soc((const uint8_t *)"HBB1SOC101", 10, &soc));
    assert(!esp_bms_xiaoha_advertised_soc((const uint8_t *)"HBBSOC012", 9, &soc));
    assert(!esp_bms_xiaoha_advertised_soc((const uint8_t *)"HBBXSOC012", 10, &soc));
    assert(!esp_bms_xiaoha_advertised_soc((const uint8_t *)"HBB1SOC012X", 11, &soc));
}

static void dl_cases(void)
{
    esp_bms_dl_session_t client = { 0 }, peer = { 0 };
    esp_bms_bms_telemetry_t telemetry = { 0 };
    uint8_t client_request[79], peer_request[79], response[160] = { 0 };
    assert(esp_bms_dl_request(&client, 1, client_request) == 79U);
    assert(client_request[0] == 0xa5 && client_request[4] == 0 && client_request[11] == 64);
    assert(esp_bms_dl_request(&client, 2, client_request) == 0U);
    assert(esp_bms_dl_request(&peer, 1, peer_request) == 79U);

    size_t length = reply(response, 0, client.serial + 1U, peer_request + 13, 64);
    assert(!esp_bms_dl_feed(&client, 2, response, length, &telemetry) && client.aes_key == 0);
    length = reply(response, 0, client.serial, peer_request + 13, 64);
    assert(!esp_bms_dl_feed(&client, 2, response, 11, &telemetry));
    assert(!esp_bms_dl_feed(&client, 3, response + 11, length - 11, &telemetry));
    assert(client.aes_key != 0 && client.private_key == 0);
    length = reply(response, 0, peer.serial, client_request + 13, 64);
    assert(!esp_bms_dl_feed(&peer, 2, response, length, &telemetry));
    assert(peer.aes_key != 0 && memcmp(client.iv, peer.iv, 16) == 0);

    assert(esp_bms_dl_request(&client, 4, client_request) == 16U);
    uint8_t request_wire[32], request_plain[16];
    size_t request_length;
    memcpy(request_wire, peer.iv, 16);
    memcpy(request_wire + 16, client_request, 16);
    assert(psa_cipher_decrypt(peer.aes_key, PSA_ALG_CBC_NO_PADDING, request_wire, sizeof(request_wire),
                              request_plain, sizeof(request_plain), &request_length) == PSA_SUCCESS);
    assert(request_length == 16 && request_plain[4] == 0x17 && request_plain[11] == 0 && request_plain[15] == 0);

    uint8_t payload[142] = { 0 }, wire[160];
    memcpy(payload, "DL-BMS", 6);
    payload[33] = 2;
    put_le16(payload + 34, 300);
    put_le16(payload + 38, 225);
    put_le16(payload + 42, 567);
    put_le16(payload + 44, (uint16_t)-42);
    put_le16(payload + 50, 75);
    payload[52] = 2;
    payload[53] = 25;
    payload[54] = (uint8_t)-3;
    put_le16(payload + 68, 20);
    put_le16(payload + 70, 567);
    put_le16(payload + 78, 4200);
    put_le16(payload + 80, 56012);
    for (unsigned attempt = 0; attempt < 2; ++attempt) {
        length = reply(response, 0x17, client.serial, payload, sizeof(payload));
        if (attempt == 0) {
            response[length - 1] ^= 1U;
        }
        memset(response + length, 0, sizeof(response) - length);
        psa_cipher_operation_t operation = PSA_CIPHER_OPERATION_INIT;
        size_t written, tail;
        assert(psa_cipher_encrypt_setup(&operation, peer.aes_key, PSA_ALG_CBC_NO_PADDING) == PSA_SUCCESS);
        assert(psa_cipher_set_iv(&operation, peer.iv, 16) == PSA_SUCCESS);
        assert(psa_cipher_update(&operation, response, sizeof(response), wire, sizeof(wire), &written) == PSA_SUCCESS);
        assert(psa_cipher_finish(&operation, wire + written, sizeof(wire) - written, &tail) == PSA_SUCCESS);
        assert(written + tail == sizeof(wire));
        assert(!esp_bms_dl_feed(&client, 5, wire, 21, &telemetry));
        assert(!esp_bms_dl_feed(&client, 6, wire + 21, 104, &telemetry));
        assert(esp_bms_dl_feed(&client, 7, wire + 125, 35, &telemetry) == (attempt == 1));
    }
    assert(telemetry.partial && telemetry.pack_voltage_mv == 56700 && telemetry.current_deci_amps == -42);
    assert(telemetry.soc_percent == 75 && telemetry.total_capacity_mah == 30000 && telemetry.capacity_remaining_mah == 22500);
    assert(telemetry.total_cycle_valid && telemetry.total_cycle_mah == 56700);
    assert(telemetry.min_cell_voltage_mv == 4180 && telemetry.max_cell_voltage_mv == 4200);
    assert(telemetry.average_cell_voltage_mv == 4190 && telemetry.delta_cell_voltage_mv == 20);
    assert(telemetry.temperature_valid[1] && telemetry.temperatures_celsius[1] == -3);
    assert(!esp_bms_dl_feed(&client, 8, wire, sizeof(wire), &telemetry));
    esp_bms_dl_reset(&client);
    esp_bms_dl_reset(&peer);
    assert(client.aes_key == 0 && client.private_key == 0 && client.deadline_us == 0);
}

int main(void)
{
    xiaoha_cases();
    dl_cases();
    return 0;
}

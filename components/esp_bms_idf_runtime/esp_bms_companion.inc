#define COMPANION_CHUNK_BYTES 128U
#define COMPANION_HTTP_CHUNK_BYTES 1024U
#define COMPANION_HTTP_BODY_MAX (2U * COMPANION_HTTP_CHUNK_BYTES + 128U)
#define COMPANION_MUSIC_HEADER_BYTES 14U
#define COMPANION_MUSIC_PACKET_MAX 508U

static uint16_t runtime_companion_read_le16(const uint8_t *bytes)
{
    return (uint16_t)(bytes[0] | ((uint16_t)bytes[1] << 8));
}

static uint32_t runtime_companion_read_le32(const uint8_t *bytes)
{
    return runtime_companion_read_le16(bytes) | ((uint32_t)runtime_companion_read_le16(bytes + 2) << 16);
}

static int runtime_companion_music_post(const uint8_t *packet, size_t length)
{
    if (length < COMPANION_MUSIC_HEADER_BYTES || length > COMPANION_MUSIC_PACKET_MAX) return 400;
    const uint8_t operation = packet[0];
    const uint8_t field = packet[1];
    const uint32_t track = runtime_companion_read_le32(packet + 2);
    const uint16_t width = runtime_companion_read_le16(packet + 6);
    const uint16_t height = runtime_companion_read_le16(packet + 8);
    const uint32_t offset = runtime_companion_read_le32(packet + 10);
    if (esp_bms_lvgl_bridge_lock(1000) != ESP_OK) return 503;
    const esp_err_t result = esp_bms_lvgl_ui_companion_music(operation, field, track, width, height, offset,
        packet + COMPANION_MUSIC_HEADER_BYTES, length - COMPANION_MUSIC_HEADER_BYTES);
    esp_bms_lvgl_bridge_unlock();
    if (result != ESP_OK) {
        ESP_LOGW(TAG, "[companion] music track=%lu op=%u field=%u offset=%lu: %s",
                 (unsigned long)track, operation, field, (unsigned long)offset, esp_err_to_name(result));
    }
    return result == ESP_OK ? 204 : result == ESP_ERR_NO_MEM ? 503 : 400;
}

static bool runtime_companion_info(char *json, size_t length, uint32_t ble_session)
{
    if (esp_bms_lvgl_bridge_lock(1000) != ESP_OK) return false;
    lv_display_t *display = lv_display_get_default();
    const int width = display ? lv_display_get_horizontal_resolution(display) : 0;
    const int height = display ? lv_display_get_vertical_resolution(display) : 0;
    const int page = esp_bms_lvgl_ui_companion_page();
    uint32_t action_id = 0, action = 0;
    static uint32_t boot_id;
    if (!boot_id) boot_id = esp_random() | 1U;
    uint8_t action_value = 0;
    if (ble_session) esp_bms_lvgl_ui_companion_ble_action(ble_session, &action_id, &action, &action_value);
    else esp_bms_lvgl_ui_companion_action(&action_id, &action);
    esp_bms_lvgl_bridge_unlock();
    char capability[48];
    if (ble_session) {
        snprintf(capability, sizeof(capability), ",\"phone_volume\":true,\"action_value\":%u", (unsigned)action_value);
    } else {
        snprintf(capability, sizeof(capability), ",\"http_chunk_bytes\":%u", COMPANION_HTTP_CHUNK_BYTES);
    }
    const int n = snprintf(json, length,
        "{\"version\":1,\"boot_id\":%lu,\"action_id\":%lu,\"action\":%lu,\"page\":%d,\"width\":%d,\"height\":%d,\"music_height\":%d,\"music_rows\":true,\"music_progress\":true,\"encoding\":\"rle4\",\"chunk_bytes\":%u%s}",
        (unsigned long)boot_id, (unsigned long)action_id, (unsigned long)action, page, width, height,
        height > 120 ? height - 120 : 0, COMPANION_CHUNK_BYTES, capability);
    return n > 0 && (size_t)n < length;
}

static int runtime_companion_post(const char *body, char *hex, size_t hex_len, uint32_t ble_session)
{
    char operation[12] = {0};
    hex[0] = '\0';
    uint32_t slot = 0, frame = 0, width = 0, height = 0, offset = 0;
    bool found = false;
    if (!runtime_json_get_string(body, "op", operation, sizeof(operation), &found) || !found ||
        !runtime_json_get_u32(body, "slot", &slot, &found) || !found || slot > 1U) return 400;
    if (strcmp(operation, "volume") == 0) {
        if (!ble_session || slot != 0U ||
            !runtime_json_get_u32(body, "offset", &offset, &found) || !found || offset > 100U) return 400;
        if (esp_bms_lvgl_bridge_lock(1000) != ESP_OK) return 503;
        const esp_err_t result = esp_bms_lvgl_ui_companion_phone_volume_report(ble_session, (uint8_t)offset);
        esp_bms_lvgl_bridge_unlock();
        return result == ESP_OK ? 204 : 400;
    }
    if (!runtime_json_get_u32(body, "frame", &frame, &found) ||
        !runtime_json_get_u32(body, "width", &width, &found) || width > 480U ||
        !runtime_json_get_u32(body, "height", &height, &found) || height > 480 ||
        !runtime_json_get_u32(body, "offset", &offset, &found) ||
        !runtime_json_get_string(body, "data", hex, hex_len, &found)) return 400;
    const size_t n = strlen(hex);
    /* 复用十六进制缓冲保存解码后的字节。 */
    uint8_t *data = (uint8_t *)hex;
    if (n & 1U) return 400;
    for (size_t i = 0; i < n; ++i) {
        const char c = hex[i];
        const int v = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
        if (v < 0) return 400;
        if (!(i & 1U)) data[i / 2] = v << 4;
        else data[i / 2] |= v;
    }
    if (esp_bms_lvgl_bridge_lock(1000) != ESP_OK) return 503;
    const bool volume_ack = ble_session && slot == 0U && strcmp(operation, "ack") == 0 &&
        esp_bms_lvgl_ui_companion_phone_volume_ack(ble_session, frame);
    const esp_err_t result = volume_ack ? ESP_OK : esp_bms_lvgl_ui_companion(slot, operation, frame,
        (uint16_t)width, (uint16_t)height, offset, data, n / 2U);
    esp_bms_lvgl_bridge_unlock();
    if (result != ESP_OK) {
        ESP_LOGW(TAG, "[companion] slot=%lu frame=%lu op=%s offset=%lu: %s",
                 (unsigned long)slot, (unsigned long)frame, operation,
                 (unsigned long)offset, esp_err_to_name(result));
    }
    return result == ESP_OK ? 204 : result == ESP_ERR_NO_MEM ? 503 : 400;
}

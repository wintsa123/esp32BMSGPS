#include "esp_bms_instrument_theme_package.h"

#include <string.h>

static uint32_t theme_rgb(const uint8_t *bytes)
{
    return ((uint32_t)bytes[0] << 16U) | ((uint32_t)bytes[1] << 8U) | bytes[2];
}

bool esp_bms_instrument_theme_decode(const uint8_t *data, size_t size,
                                     esp_bms_instrument_theme_t *theme)
{
    if (!data || !theme || size != ESP_BMS_INSTRUMENT_THEME_PACKAGE_SIZE ||
        memcmp(data, "BMST", 4U) != 0 || data[4] != 1U ||
        (data[5] != ESP_BMS_INSTRUMENT_LAYOUT_ARC && data[5] != ESP_BMS_INSTRUMENT_LAYOUT_BAR)) {
        return false;
    }

    const uint16_t duration = (uint16_t)data[6] | ((uint16_t)data[7] << 8U);
    if (duration < 500U || duration > 5000U || data[8] == 0U) {
        return false;
    }

    bool padding = false;
    char id[ESP_BMS_INSTRUMENT_THEME_ID_SIZE + 1U] = {0};
    for (size_t i = 0; i < ESP_BMS_INSTRUMENT_THEME_ID_SIZE; ++i) {
        const uint8_t ch = data[8U + i];
        if (ch == 0U) {
            padding = true;
        } else if (padding || !((ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '-')) {
            return false;
        }
        id[i] = (char)ch;
    }
    if (strcmp(id, "default") == 0) {
        return false;
    }

    const uint32_t background = theme_rgb(data + 20U);
    const uint32_t foreground = theme_rgb(data + 23U);
    const uint32_t accent = theme_rgb(data + 26U);
    const uint32_t warning = theme_rgb(data + 29U);
    if (foreground == background || accent == background || warning == background) {
        return false;
    }

    *theme = (esp_bms_instrument_theme_t){
        .layout = data[5],
        .animation_ms = duration,
        .background_rgb = background,
        .foreground_rgb = foreground,
        .accent_rgb = accent,
        .warning_rgb = warning,
    };
    memcpy(theme->id, id, sizeof(id));
    return true;
}

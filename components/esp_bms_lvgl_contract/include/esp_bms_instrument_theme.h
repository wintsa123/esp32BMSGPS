#ifndef ESP_BMS_INSTRUMENT_THEME_H
#define ESP_BMS_INSTRUMENT_THEME_H

#include <stdint.h>

#define ESP_BMS_INSTRUMENT_THEME_PACKAGE_SIZE 32U
#define ESP_BMS_INSTRUMENT_THEME_ID_SIZE 12U

typedef enum {
    ESP_BMS_INSTRUMENT_LAYOUT_DEFAULT = 0,
    ESP_BMS_INSTRUMENT_LAYOUT_ARC = 1,
    ESP_BMS_INSTRUMENT_LAYOUT_BAR = 2,
} esp_bms_instrument_layout_t;

typedef struct {
    uint8_t layout;
    uint16_t animation_ms;
    uint32_t background_rgb;
    uint32_t foreground_rgb;
    uint32_t accent_rgb;
    uint32_t warning_rgb;
    char id[ESP_BMS_INSTRUMENT_THEME_ID_SIZE + 1U];
} esp_bms_instrument_theme_t;

#endif

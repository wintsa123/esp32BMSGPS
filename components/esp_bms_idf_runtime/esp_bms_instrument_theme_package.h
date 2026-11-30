#ifndef ESP_BMS_INSTRUMENT_THEME_PACKAGE_H
#define ESP_BMS_INSTRUMENT_THEME_PACKAGE_H

#include <stdbool.h>
#include <stddef.h>
#include "esp_bms_instrument_theme.h"

/* BMST v1: magic, version, layout, duration LE, 12-byte ID, and four RGB triplets. */
bool esp_bms_instrument_theme_decode(const uint8_t *data, size_t size,
                                     esp_bms_instrument_theme_t *theme);

#endif

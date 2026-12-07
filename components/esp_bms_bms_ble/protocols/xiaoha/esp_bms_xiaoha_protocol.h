#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

bool esp_bms_xiaoha_advertised_soc(const uint8_t *name, size_t length, uint16_t *soc);

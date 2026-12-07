#include "esp_bms_xiaoha_protocol.h"

static bool xiaoha_digit(uint8_t byte)
{
    return byte >= '0' && byte <= '9';
}

static bool xiaoha_letter(uint8_t byte, uint8_t uppercase)
{
    return byte == uppercase || byte == uppercase + ('a' - 'A');
}

bool esp_bms_xiaoha_advertised_soc(const uint8_t *name, size_t length, uint16_t *soc)
{
    if (length < 10U || !xiaoha_letter(name[0], 'H') ||
        !xiaoha_letter(name[1], 'B') || !xiaoha_letter(name[2], 'B')) {
        return false;
    }
    const size_t suffix = length - 6U;
    for (size_t i = 3U; i < suffix; ++i) {
        if (!xiaoha_digit(name[i])) {
            return false;
        }
    }
    if (!xiaoha_letter(name[suffix], 'S') || !xiaoha_letter(name[suffix + 1U], 'O') ||
        !xiaoha_letter(name[suffix + 2U], 'C') || !xiaoha_digit(name[suffix + 3U]) ||
        !xiaoha_digit(name[suffix + 4U]) || !xiaoha_digit(name[suffix + 5U])) {
        return false;
    }
    const uint16_t value = (uint16_t)((name[suffix + 3U] - '0') * 100U +
                                      (name[suffix + 4U] - '0') * 10U + name[suffix + 5U] - '0');
    if (value > 100U) {
        return false;
    }
    *soc = value;
    return true;
}

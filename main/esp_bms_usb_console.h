#pragma once

#include "esp_bms_idf_runtime.h"

void esp_bms_usb_console_init(void);
void esp_bms_usb_console_poll_uart(void);
void esp_bms_usb_console_poll(const esp_bms_idf_runtime_t *runtime,
                             esp_bms_lvgl_action_event_t *event);

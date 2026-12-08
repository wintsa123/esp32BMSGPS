#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "driver/gpio.h"
#include "esp_bms_lvgl_contract.h"
#include "esp_err.h"
#include "esp_lcd_types.h"
#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    ESP_BMS_DISPLAY_ROTATION_PORTRAIT = 0,
    ESP_BMS_DISPLAY_ROTATION_LANDSCAPE,
    ESP_BMS_DISPLAY_ROTATION_INVERTED_PORTRAIT,
    ESP_BMS_DISPLAY_ROTATION_INVERTED_LANDSCAPE,
} esp_bms_display_rotation_t;

typedef enum {
    ESP_BMS_LVGL_DISPLAY_BUS_SPI = 0,
    ESP_BMS_LVGL_DISPLAY_BUS_I80,
} esp_bms_lvgl_display_bus_t;

typedef enum {
    ESP_BMS_LVGL_PANEL_ST7789 = 0,
    ESP_BMS_LVGL_PANEL_ST7796,
    ESP_BMS_LVGL_PANEL_ILI9488,
    ESP_BMS_LVGL_PANEL_ILI9341,
    ESP_BMS_LVGL_PANEL_GC9A01,
} esp_bms_lvgl_panel_driver_t;

typedef enum {
    ESP_BMS_LVGL_TOUCH_NONE = 0,
    ESP_BMS_LVGL_TOUCH_XPT2046,
    ESP_BMS_LVGL_TOUCH_FT5X06,
    ESP_BMS_LVGL_TOUCH_GT1151,
    ESP_BMS_LVGL_TOUCH_GT911,
    ESP_BMS_LVGL_TOUCH_CST816S,
} esp_bms_lvgl_touch_driver_t;

typedef struct {
    esp_bms_lvgl_display_bus_t display_bus;
    esp_bms_lvgl_panel_driver_t panel_driver;
    esp_bms_lvgl_touch_driver_t touch_driver;
    gpio_num_t pin_miso;
    gpio_num_t pin_mosi;
    gpio_num_t pin_sclk;
    gpio_num_t pin_cs;
    gpio_num_t pin_dc;
    gpio_num_t pin_reset;
    gpio_num_t pin_backlight;
    gpio_num_t pin_expander_sda;
    gpio_num_t pin_expander_scl;
    bool use_xl9555_expander;
    gpio_num_t i80_data_pins[16];
    gpio_num_t pin_rd;
    gpio_num_t pin_wr;
    uint8_t i80_bus_width;
    gpio_num_t pin_touch_miso;
    gpio_num_t pin_touch_mosi;
    gpio_num_t pin_touch_sclk;
    gpio_num_t pin_touch_cs;
    gpio_num_t pin_touch_irq;
    gpio_num_t pin_touch_reset;
    gpio_num_t pin_touch_sda;
    gpio_num_t pin_touch_scl;
    int backlight_on_level;
    uint32_t pixel_clock_hz;
    uint16_t physical_width;
    uint16_t physical_height;
    esp_bms_display_rotation_t rotation;
    bool panel_mirror_x;
    lcd_rgb_element_order_t rgb_element_order;
    bool invert_color;
    uint8_t spi_mode;
    bool i80_swap_color_bytes;
    bool i80_pclk_active_neg;
    bool i80_pclk_idle_low;
    bool touch_use_irq;
    bool touch_swap_xy;
    bool touch_mirror_x;
    bool touch_mirror_y;
    uint16_t touch_i2c_address;
    uint32_t touch_i2c_clock_hz;
    uint8_t touch_i2c_control_phase_bytes;
    uint8_t touch_i2c_dc_bit_offset;
    uint8_t touch_i2c_cmd_bits;
    uint8_t touch_i2c_param_bits;
    bool touch_i2c_disable_control_phase;
    bool touch_i2c_internal_pullup;
    uint8_t touch_reset_level;
    uint8_t touch_irq_level;
    uint32_t power_on_delay_ms;
} esp_bms_lvgl_bridge_config_t;

typedef struct {
    uint32_t invalidated_area_count;
    uint64_t invalidated_pixel_count;
    uint32_t render_count;
    uint64_t render_total_us;
    uint32_t render_max_us;
    uint32_t flush_count;
    uint64_t flush_total_us;
    uint32_t flush_max_us;
    uint32_t flush_wait_count;
    uint64_t flush_wait_total_us;
    uint32_t flush_wait_max_us;
} esp_bms_lvgl_bridge_metrics_t;

typedef struct {
    uint32_t decode_us;
    uint32_t present_us;
} esp_bms_lvgl_bridge_cast_metrics_t;

esp_err_t esp_bms_lvgl_bridge_init(const esp_bms_lvgl_bridge_config_t *config);
esp_err_t esp_bms_lvgl_bridge_start(void);
esp_err_t esp_bms_lvgl_bridge_set_brightness(uint8_t percent);
esp_err_t esp_bms_lvgl_bridge_set_rotation(esp_bms_display_rotation_t rotation);
esp_err_t esp_bms_lvgl_bridge_get_logical_resolution(esp_bms_display_rotation_t rotation,
                                                      uint16_t *width,
                                                      uint16_t *height);
esp_err_t esp_bms_lvgl_bridge_pause_for_cast(void);
esp_err_t esp_bms_lvgl_bridge_enter_cast(void);
esp_err_t esp_bms_lvgl_bridge_exit_cast(void);
esp_err_t esp_bms_lvgl_bridge_resume_after_cast(void);
/* Cast-mode touch readback in the current cast rotation's logical coordinates.
 * The LVGL indev stays disabled during casting, so this is the only reader. */
esp_err_t esp_bms_lvgl_bridge_read_cast_touch(uint16_t *x, uint16_t *y, bool *pressed);
esp_err_t esp_bms_lvgl_bridge_load_touch_calibration(void);
esp_err_t esp_bms_lvgl_bridge_begin_touch_calibration(void);
esp_err_t esp_bms_lvgl_bridge_add_touch_calibration_sample(uint8_t target_index,
                                                           uint16_t observed_x,
                                                           uint16_t observed_y,
                                                           uint16_t target_x,
                                                           uint16_t target_y,
                                                           bool *finished);
void esp_bms_lvgl_bridge_cancel_touch_calibration(void);
esp_err_t esp_bms_lvgl_bridge_reset_touch_calibration(void);
bool esp_bms_lvgl_bridge_touch_calibration_supported(void);
bool esp_bms_lvgl_bridge_native_gestures_supported(void);
bool esp_bms_lvgl_bridge_take_native_gesture(esp_bms_lvgl_native_gesture_t *gesture);
esp_err_t esp_bms_lvgl_bridge_lock(int32_t timeout_ms);
void esp_bms_lvgl_bridge_unlock(void);
esp_err_t esp_bms_lvgl_bridge_capture_screen_jpeg(uint8_t **jpeg, size_t *jpeg_bytes);
esp_err_t esp_bms_lvgl_bridge_inject_remote_touch(uint16_t x, uint16_t y, bool pressed);
/* Caller holds the LVGL bridge lock. Cast pixels stay RGB565 big-endian. */
esp_err_t esp_bms_lvgl_bridge_present_jpeg(uint32_t sequence,
                                           esp_bms_display_rotation_t rotation,
                                           const uint8_t *jpeg,
                                           size_t jpeg_bytes,
                                           esp_bms_lvgl_bridge_cast_metrics_t *metrics);
lv_display_t *esp_bms_lvgl_bridge_get_display(void);
lv_indev_t *esp_bms_lvgl_bridge_get_touch(void);
/* Call these while holding the bridge lock. */
void esp_bms_lvgl_bridge_reset_metrics(void);
void esp_bms_lvgl_bridge_get_metrics(esp_bms_lvgl_bridge_metrics_t *metrics);

#ifdef __cplusplus
}
#endif

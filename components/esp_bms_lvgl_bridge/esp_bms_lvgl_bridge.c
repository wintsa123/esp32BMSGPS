#include "esp_bms_lvgl_bridge.h"

#include <limits.h>
#include <stdbool.h>
#include <stddef.h>
#if CONFIG_ESP_BMS_LVGL_BRIDGE_BACKLIGHT_DIMMING
#include <stdatomic.h>
#endif
#include <string.h>
#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "driver/ledc.h"
#include "driver/spi_master.h"
#include "esp_attr.h"
#include "esp_check.h"
#include "esp_heap_caps.h"
#include "esp_lcd_io_i2c.h"
#include "esp_lcd_io_i80.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_vendor.h"
#include "esp_lcd_touch.h"
#include "esp_timer.h"
#if ESP_BMS_PROFILE_TOUCH_FT5X06
#include "esp_lcd_touch_ft5x06.h"
#endif
#if ESP_BMS_PROFILE_TOUCH_GT1151
#include "esp_lcd_touch_gt1151.h"
#endif
#if ESP_BMS_PROFILE_TOUCH_GT911
#include "esp_lcd_touch_gt911.h"
#endif
#if ESP_BMS_PROFILE_TOUCH_CST816S
#include "esp_lcd_touch_cst816s.h"
#endif
#if ESP_BMS_PROFILE_TOUCH_XPT2046
#include "esp_lcd_touch_xpt2046.h"
#endif
#if ESP_BMS_PROFILE_PANEL_ILI9488
#include "esp_lcd_ili9488.h"
#endif
#if ESP_BMS_PROFILE_PANEL_ILI9341
#include "esp_lcd_ili9341.h"
#endif
#if ESP_BMS_PROFILE_PANEL_GC9A01
#include "esp_lcd_gc9a01.h"
#endif
#if ESP_BMS_PROFILE_PANEL_ST7796
#include "esp_lcd_st7796.h"
#endif
#include "esp_bms_lvgl_contract.h"
#include "esp_lv_adapter.h"
#include "esp_lv_adapter_input.h"
#include "esp_jpeg_dec.h"
#include "esp_jpeg_enc.h"
#include "src/draw/snapshot/lv_snapshot.h"
#include "src/draw/sw/lv_draw_sw.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs.h"
#include "soc/soc_caps.h"

static const char *TAG = "bms_lvgl_bridge";

#define BACKLIGHT_PWM_FREQ_HZ 5000U
#define BACKLIGHT_PWM_DUTY_BITS 10U
#define BACKLIGHT_PWM_DUTY_MAX ((1U << BACKLIGHT_PWM_DUTY_BITS) - 1U)
#define BACKLIGHT_PWM_MODE LEDC_LOW_SPEED_MODE
/* How long a draw waits for the previous I80 DMA transfer to release the shared buffer. */
#define I80_TRANS_DONE_WAIT_MS 50U
#define BACKLIGHT_PWM_TIMER LEDC_TIMER_0
#define BACKLIGHT_PWM_CHANNEL LEDC_CHANNEL_0
#if CONFIG_ESP_BMS_LVGL_BRIDGE_BACKLIGHT_DIMMING
#define XL9555_BACKLIGHT_PWM_PERIOD_US 2000U
#define XL9555_BACKLIGHT_NOTIFY_TIMER BIT0
#define XL9555_BACKLIGHT_NOTIFY_UPDATE BIT1
#define XL9555_BACKLIGHT_TASK_STACK_BYTES 3072U
#define XL9555_BACKLIGHT_TASK_PRIORITY 7U
#endif
#define XL9555_I2C_ADDRESS 0x20U
#define XL9555_I2C_CLOCK_HZ 400000U
#define XL9555_OUTPUT_PORT0_REG 0x02U
#define XL9555_CONFIG_PORT0_REG 0x06U
#define XL9555_TP_RESET_BIT 0x01U
#define XL9555_LCD_RESET_BIT 0x02U
#define XL9555_SD_CS_BIT 0x04U
#define XL9555_BACKLIGHT_BIT 0x08U
#define XL9555_LED_OFF_BIT 0x10U
#define LVGL_SPI_DRAW_BUFFER_HEIGHT CONFIG_ESP_BMS_LVGL_BRIDGE_SPI_DRAW_BUFFER_HEIGHT
#define LVGL_TASK_MAX_DELAY_MS CONFIG_ESP_BMS_LVGL_BRIDGE_TASK_MAX_DELAY_MS
#if CONFIG_FREERTOS_NUMBER_OF_CORES > 1
#define LVGL_TASK_CORE_ID 1
#define BACKLIGHT_TASK_CORE_ID 1
#else
#define LVGL_TASK_CORE_ID 0
#define BACKLIGHT_TASK_CORE_ID 0
#endif
#define TOUCH_CALIBRATION_VERSION 1U
#define TOUCH_CALIBRATION_POINT_COUNT 4U
#define TOUCH_CALIBRATION_NVS_NAMESPACE "esp_bms"
#define TOUCH_CALIBRATION_NVS_KEY "touch_cal"
#define TOUCH_FILTER_HISTORY_COUNT 3U
#define TOUCH_FILTER_MIN_SPIKE_DISTANCE 24U
#define TOUCH_FILTER_MAX_SPEED_PX_PER_MS 4U
#define TOUCH_FILTER_LOG_INTERVAL_MS 1000U
#define TOUCH_FILTER_PRESS_STABILITY_DISTANCE 16U
#define CAST_FRAME_BUFFER_ALIGNMENT 16U
#define CAST_PRESENT_STRIP_ROWS 40U
/* Touch feedback drawn over the cast picture. */
#define CAST_TRAIL_POINTS 32U
#define CAST_TRAIL_TTL_US INT64_C(350000)
#define CAST_TRAIL_RGB565 0x07FFU
#define CAST_TOUCH_DOT_RADIUS 5
#define CAST_LONGPRESS_HINT_US INT64_C(2000000)
#define CAST_LONGPRESS_RGB565 0xF800U
#if ESP_BMS_PROFILE_TOUCH_GT1151
#define GT1151_GESTURE_REGISTER 0x814CU
#define GT1151_POINT_STATUS_REGISTER 0x814EU
#define GT1151_POINT_STATUS_READY_BIT 0x80U
#endif
#if CONFIG_ESP_BMS_LVGL_BRIDGE_DOUBLE_BUFFER
#define LVGL_REQUIRE_DOUBLE_BUFFER true
#else
#define LVGL_REQUIRE_DOUBLE_BUFFER false
#endif
/* Full-frame I80 refresh: render one whole PSRAM frame per flush and push it to
 * the panel as a few back-to-back transfers instead of letting the 40-row bands
 * fall wherever the renderer happens to be, which is what made page drags and
 * carousel transitions look torn.
 *
 * The frame still travels through the internal DMA bounce buffer: the I80 DMA
 * cannot read a PSRAM draw buffer reliably (the panel shows garbage), so the
 * full frame is copied out in chunks that are large enough for the tear to
 * collapse into one sweep.
 *
 * Only the ST7796 I80 path implements this callback, so every other panel, bus
 * width, or board keeps the partial-refresh behaviour. See
 * CONFIG_ESP_BMS_LVGL_BRIDGE_FULL_REFRESH_DOUBLE_BUFFER. */
#if CONFIG_ESP_BMS_LVGL_BRIDGE_FULL_REFRESH_DOUBLE_BUFFER && ESP_BMS_PROFILE_PANEL_ST7796
#define LVGL_FULL_REFRESH_DOUBLE_BUFFER true
#else
#define LVGL_FULL_REFRESH_DOUBLE_BUFFER false
#endif
/* Rows per I80 transfer on the full-frame path, and how many bounce buffers are
 * rotated so the next copy overlaps the transfer already in flight. At 480 px,
 * two 20-row RGB565 buffers use 37.5 KiB of internal DMA RAM in total, leaving
 * room for the Wi-Fi driver alongside active BLE connections. */
#define LVGL_FULL_FRAME_CHUNK_ROWS 20U
#define I80_BOUNCE_BUFFER_COUNT 2U

static esp_lcd_panel_io_handle_t s_panel_io;
static esp_lcd_panel_handle_t s_panel;
#if ESP_BMS_PROFILE_PANEL_ST7796
/* Partial mode fills buffer 0 once per flush. The full-frame path rotates every
 * bounce buffer, so a copy can start while the previous DMA is still reading. */
static void *s_i80_draw_buffer[I80_BOUNCE_BUFFER_COUNT];
static size_t s_i80_draw_buffer_bytes;
static SemaphoreHandle_t s_i80_trans_done_sem;
/* Transfers submitted but not yet completed. Started from the LVGL task and
 * retired from the I80 completion ISR, so both sides take the spinlock; a plain
 * atomic would risk an out-of-line libatomic call inside the ISR. */
static volatile uint32_t s_i80_trans_in_flight;
static portMUX_TYPE s_i80_trans_lock = portMUX_INITIALIZER_UNLOCKED;

/* Bounce-buffer bookkeeping shared with the I80 completion ISR. */
static inline uint32_t i80_trans_pending(void)
{
    portENTER_CRITICAL(&s_i80_trans_lock);
    const uint32_t pending = s_i80_trans_in_flight;
    portEXIT_CRITICAL(&s_i80_trans_lock);
    return pending;
}

static inline void i80_trans_started(void)
{
    portENTER_CRITICAL(&s_i80_trans_lock);
    ++s_i80_trans_in_flight;
    portEXIT_CRITICAL(&s_i80_trans_lock);
}
#endif
static esp_lcd_panel_io_handle_t s_touch_io;
static esp_lcd_touch_handle_t s_touch;
static i2c_master_bus_handle_t s_touch_i2c_bus;
static i2c_master_bus_handle_t s_expander_i2c_bus;
static i2c_master_dev_handle_t s_xl9555;
static lv_display_t *s_display;
static lv_indev_t *s_touch_indev;
static lv_indev_t *s_remote_touch_indev;
static lv_point_t s_remote_touch_point;
static bool s_remote_touch_pressed;
static gpio_num_t s_backlight_pin = GPIO_NUM_NC;
static esp_bms_display_rotation_t s_rotation = ESP_BMS_DISPLAY_ROTATION_LANDSCAPE;
static uint16_t s_physical_width;
static uint16_t s_physical_height;
static bool s_panel_mirror_x;
static bool s_touch_base_swap_xy;
static bool s_touch_base_mirror_x;
static bool s_touch_base_mirror_y;
static uint16_t s_touch_raw_width;
static uint16_t s_touch_raw_height;
static bool s_backlight_pwm_ready;
static bool s_xl9555_backlight;
static uint8_t s_xl9555_output_port0;
#if CONFIG_ESP_BMS_LVGL_BRIDGE_BACKLIGHT_DIMMING
static atomic_uchar s_xl9555_brightness_percent;
static esp_timer_handle_t s_xl9555_backlight_timer;
static TaskHandle_t s_xl9555_backlight_task;
static StaticTask_t s_xl9555_backlight_task_storage;
static StackType_t s_xl9555_backlight_task_stack[XL9555_BACKLIGHT_TASK_STACK_BYTES /
                                                sizeof(StackType_t)];
#endif
static bool s_initialized;
static bool s_cast_mode;
static bool s_cast_adapter_paused;
static uint8_t *s_cast_frame_buffer;
static size_t s_cast_frame_buffer_bytes;
static jpeg_dec_handle_t s_cast_decoder;
static uint16_t s_cast_decoder_width;
static uint16_t s_cast_decoder_height;
/* Cast mode reads the panel directly; the LVGL indev path stays disabled there. */
static esp_lcd_touch_point_data_t s_cast_touch_hold;
static bool s_cast_touch_hold_valid;

typedef struct {
    uint16_t x;
    uint16_t y;
    int64_t at_us;
} cast_trail_point_t;

static cast_trail_point_t s_cast_trail[CAST_TRAIL_POINTS];
static uint8_t s_cast_trail_count;
static uint8_t s_cast_trail_next;
static portMUX_TYPE s_cast_trail_lock = portMUX_INITIALIZER_UNLOCKED;
static int64_t s_cast_touch_down_us;
static bool s_cast_touch_down;

static void cast_trail_reset(void);
static TickType_t s_touch_last_log_tick;
static TickType_t s_touch_last_filter_log_tick;
static bool s_touch_read_callback_logged;
static bool s_touch_was_pressed;
static bool s_touch_wait_for_release;
static esp_bms_lvgl_touch_driver_t s_touch_driver = ESP_BMS_LVGL_TOUCH_NONE;
static esp_bms_lvgl_native_gesture_t s_pending_native_gesture;
#if ESP_BMS_PROFILE_TOUCH_GT1151
static uint8_t s_gt1151_latched_gesture;
static TickType_t s_gt1151_last_error_log_tick;
#endif
static esp_bms_lvgl_bridge_metrics_t s_metrics;
static int64_t s_render_started_us;
static int64_t s_flush_started_us;
static int64_t s_flush_wait_started_us;

static void cast_close_decoder(void)
{
    if (s_cast_decoder) {
        (void)jpeg_dec_close(s_cast_decoder);
        s_cast_decoder = NULL;
    }
    s_cast_decoder_width = 0U;
    s_cast_decoder_height = 0U;
}

static void bridge_metrics_record_interval(int64_t started_us,
                                           int64_t finished_us,
                                           uint32_t *count,
                                           uint64_t *total_us,
                                           uint32_t *max_us)
{
    if (started_us <= 0 || finished_us < started_us) {
        return;
    }
    const uint64_t elapsed_us = (uint64_t)(finished_us - started_us);
    const uint32_t clamped_us = elapsed_us > UINT32_MAX ? UINT32_MAX : (uint32_t)elapsed_us;
    ++*count;
    *total_us += elapsed_us;
    if (clamped_us > *max_us) {
        *max_us = clamped_us;
    }
}

static void bridge_metrics_event_cb(lv_event_t *event)
{
    const lv_event_code_t code = lv_event_get_code(event);
    const int64_t now_us = esp_timer_get_time();

    switch (code) {
    case LV_EVENT_INVALIDATE_AREA:
        {
            const lv_area_t *area = lv_event_get_invalidated_area(event);
            if (!area) {
                return;
            }
            const int64_t width = (int64_t)area->x2 - area->x1 + 1;
            const int64_t height = (int64_t)area->y2 - area->y1 + 1;
            if (width > 0 && height > 0) {
                ++s_metrics.invalidated_area_count;
                s_metrics.invalidated_pixel_count += (uint64_t)width * (uint64_t)height;
            }
        }
        break;
    case LV_EVENT_RENDER_START:
        s_render_started_us = now_us;
        break;
    case LV_EVENT_RENDER_READY:
        bridge_metrics_record_interval(s_render_started_us,
                                       now_us,
                                       &s_metrics.render_count,
                                       &s_metrics.render_total_us,
                                       &s_metrics.render_max_us);
        s_render_started_us = 0;
        break;
    case LV_EVENT_FLUSH_START:
        s_flush_started_us = now_us;
        break;
    case LV_EVENT_FLUSH_FINISH:
        bridge_metrics_record_interval(s_flush_started_us,
                                       now_us,
                                       &s_metrics.flush_count,
                                       &s_metrics.flush_total_us,
                                       &s_metrics.flush_max_us);
        s_flush_started_us = 0;
        break;
    case LV_EVENT_FLUSH_WAIT_START:
        s_flush_wait_started_us = now_us;
        break;
    case LV_EVENT_FLUSH_WAIT_FINISH:
        bridge_metrics_record_interval(s_flush_wait_started_us,
                                       now_us,
                                       &s_metrics.flush_wait_count,
                                       &s_metrics.flush_wait_total_us,
                                       &s_metrics.flush_wait_max_us);
        s_flush_wait_started_us = 0;
        break;
    default:
        break;
    }
}

typedef struct {
    uint16_t x[TOUCH_FILTER_HISTORY_COUNT];
    uint16_t y[TOUCH_FILTER_HISTORY_COUNT];
    uint16_t accepted_x;
    uint16_t accepted_y;
    esp_lcd_touch_point_data_t accepted_point;
    uint16_t candidate_x;
    uint16_t candidate_y;
    TickType_t accepted_tick;
    uint8_t count;
    bool accepted_point_valid;
    bool candidate_pending;
    bool pressed;
    bool reported;
} touch_filter_t;

typedef enum {
    TOUCH_FILTER_HOLD,
    TOUCH_FILTER_ACCEPT,
    TOUCH_FILTER_REJECTED_SPIKE,
} touch_filter_result_t;

static touch_filter_t s_touch_filter;

static esp_err_t xl9555_write(uint8_t reg, uint8_t port0, uint8_t port1)
{
    const uint8_t payload[] = { reg, port0, port1 };
    return i2c_master_transmit(s_xl9555, payload, sizeof(payload), -1);
}

static esp_err_t xl9555_set_backlight(bool on)
{
    if (on) {
        s_xl9555_output_port0 |= XL9555_BACKLIGHT_BIT;
    } else {
        s_xl9555_output_port0 &= (uint8_t)~XL9555_BACKLIGHT_BIT;
    }
    return xl9555_write(XL9555_OUTPUT_PORT0_REG, s_xl9555_output_port0, 0U);
}

#if CONFIG_ESP_BMS_LVGL_BRIDGE_BACKLIGHT_DIMMING
static void xl9555_backlight_timer_cb(void *arg)
{
    (void)xTaskNotify((TaskHandle_t)arg, XL9555_BACKLIGHT_NOTIFY_TIMER, eSetBits);
}

static void xl9555_backlight_wait(uint32_t delay_us)
{
    uint32_t notification = 0U;
    (void)xTaskNotifyWait(0U, UINT32_MAX, &notification, 0);
    const esp_err_t ret = esp_timer_start_once(s_xl9555_backlight_timer, delay_us);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "start XL9555 backlight timer failed: %s", esp_err_to_name(ret));
        return;
    }
    do {
        (void)xTaskNotifyWait(0U, UINT32_MAX, &notification, portMAX_DELAY);
    } while ((notification & XL9555_BACKLIGHT_NOTIFY_TIMER) == 0U);
    (void)esp_timer_stop(s_xl9555_backlight_timer);
}

static void xl9555_backlight_task(void *arg)
{
    (void)arg;
    for (;;) {
        const uint8_t percent = atomic_load(&s_xl9555_brightness_percent);
        if (percent == 0U || percent >= 100U) {
            ESP_ERROR_CHECK_WITHOUT_ABORT(xl9555_set_backlight(percent >= 100U));
            uint32_t notification = 0U;
            (void)xTaskNotifyWait(0U, UINT32_MAX, &notification, portMAX_DELAY);
            continue;
        }

        ESP_ERROR_CHECK_WITHOUT_ABORT(xl9555_set_backlight(true));
        xl9555_backlight_wait((XL9555_BACKLIGHT_PWM_PERIOD_US * percent) / 100U);
        ESP_ERROR_CHECK_WITHOUT_ABORT(xl9555_set_backlight(false));
        xl9555_backlight_wait((XL9555_BACKLIGHT_PWM_PERIOD_US * (100U - percent)) / 100U);
    }
}

static esp_err_t configure_xl9555_backlight_pwm(void)
{
    s_xl9555_backlight_task = xTaskCreateStaticPinnedToCore(
        xl9555_backlight_task,
        "lcd_bl",
        sizeof(s_xl9555_backlight_task_stack) / sizeof(s_xl9555_backlight_task_stack[0]),
        NULL,
        XL9555_BACKLIGHT_TASK_PRIORITY,
        s_xl9555_backlight_task_stack,
        &s_xl9555_backlight_task_storage,
        BACKLIGHT_TASK_CORE_ID);
    ESP_RETURN_ON_FALSE(s_xl9555_backlight_task, ESP_ERR_NO_MEM, TAG,
                        "create XL9555 backlight task failed");
    const esp_timer_create_args_t timer_args = {
        .callback = xl9555_backlight_timer_cb,
        .arg = s_xl9555_backlight_task,
        .dispatch_method = ESP_TIMER_TASK,
        .name = "lcd_bl",
    };
    ESP_RETURN_ON_ERROR(esp_timer_create(&timer_args, &s_xl9555_backlight_timer), TAG,
                        "create XL9555 backlight timer failed");
    return ESP_OK;
}
#endif

static esp_err_t init_xl9555(const esp_bms_lvgl_bridge_config_t *config)
{
    s_xl9555_backlight = false;
    if (!config->use_xl9555_expander) {
        return ESP_OK;
    }
    ESP_RETURN_ON_FALSE(config->pin_expander_sda != GPIO_NUM_NC &&
                            config->pin_expander_scl != GPIO_NUM_NC,
                        ESP_ERR_INVALID_ARG, TAG, "XL9555 I2C pins are required");

    const i2c_master_bus_config_t bus_config = {
        .i2c_port = -1,
        .sda_io_num = config->pin_expander_sda,
        .scl_io_num = config->pin_expander_scl,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    ESP_RETURN_ON_ERROR(i2c_new_master_bus(&bus_config, &s_expander_i2c_bus),
                        TAG, "initialize XL9555 I2C bus failed");
    const i2c_device_config_t device_config = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = XL9555_I2C_ADDRESS,
        .scl_speed_hz = XL9555_I2C_CLOCK_HZ,
    };
    ESP_RETURN_ON_ERROR(i2c_master_bus_add_device(s_expander_i2c_bus, &device_config, &s_xl9555),
                        TAG, "add XL9555 device failed");

    s_xl9555_output_port0 = XL9555_TP_RESET_BIT | XL9555_LCD_RESET_BIT |
                            XL9555_SD_CS_BIT | XL9555_LED_OFF_BIT;
    ESP_RETURN_ON_ERROR(xl9555_write(XL9555_OUTPUT_PORT0_REG, s_xl9555_output_port0, 0U),
                        TAG, "set XL9555 initial outputs failed");
    ESP_RETURN_ON_ERROR(xl9555_write(XL9555_CONFIG_PORT0_REG, 0x00U, 0xF0U),
                        TAG, "configure XL9555 directions failed");

    vTaskDelay(pdMS_TO_TICKS(10));
    s_xl9555_output_port0 &= (uint8_t)~XL9555_LCD_RESET_BIT;
    ESP_RETURN_ON_ERROR(xl9555_write(XL9555_OUTPUT_PORT0_REG, s_xl9555_output_port0, 0U),
                        TAG, "assert LCD reset failed");
    vTaskDelay(pdMS_TO_TICKS(50));
    s_xl9555_output_port0 |= XL9555_LCD_RESET_BIT;
    ESP_RETURN_ON_ERROR(xl9555_write(XL9555_OUTPUT_PORT0_REG, s_xl9555_output_port0, 0U),
                        TAG, "release LCD reset failed");
    vTaskDelay(pdMS_TO_TICKS(200));
    s_xl9555_backlight = true;
    ESP_LOGI(TAG, "XL9555 initialized addr=0x%02x LCD reset and backlight ready",
             XL9555_I2C_ADDRESS);
    return ESP_OK;
}

typedef struct {
    uint32_t version;
    int32_t x_min;
    int32_t x_max;
    int32_t y_min;
    int32_t y_max;
} touch_calibration_t;

typedef struct {
    touch_calibration_t previous;
    int32_t observed_x[TOUCH_CALIBRATION_POINT_COUNT];
    int32_t observed_y[TOUCH_CALIBRATION_POINT_COUNT];
    int32_t target_x[TOUCH_CALIBRATION_POINT_COUNT];
    int32_t target_y[TOUCH_CALIBRATION_POINT_COUNT];
    uint8_t seen_mask;
    bool active;
    bool previous_valid;
} touch_calibration_session_t;

static touch_calibration_t s_touch_calibration;
static touch_calibration_session_t s_touch_calibration_session;
static bool s_touch_calibration_valid;

static void touch_rotation_flags(esp_bms_display_rotation_t rotation,
                                 bool *swap_xy,
                                 bool *mirror_x,
                                 bool *mirror_y);

static int32_t clamp_coordinate(int32_t value, int32_t maximum)
{
    if (value < 0) {
        return 0;
    }
    return value > maximum ? maximum : value;
}

static void touch_display_to_canonical(uint16_t display_x,
                                       uint16_t display_y,
                                       int32_t *canonical_x,
                                       int32_t *canonical_y)
{
    bool swap_xy = false;
    bool mirror_x = false;
    bool mirror_y = false;
    touch_rotation_flags(s_rotation, &swap_xy, &mirror_x, &mirror_y);

    int32_t x = display_x;
    int32_t y = display_y;
    if (swap_xy) {
        const int32_t temporary = x;
        x = y;
        y = temporary;
    }
    if (mirror_x) {
        x = (int32_t)s_touch_raw_width - 1 - x;
    }
    if (mirror_y) {
        y = (int32_t)s_touch_raw_height - 1 - y;
    }
    *canonical_x = clamp_coordinate(x, s_touch_raw_width - 1);
    *canonical_y = clamp_coordinate(y, s_touch_raw_height - 1);
}

static void touch_canonical_to_display(int32_t canonical_x,
                                       int32_t canonical_y,
                                       uint16_t *display_x,
                                       uint16_t *display_y)
{
    bool swap_xy = false;
    bool mirror_x = false;
    bool mirror_y = false;
    touch_rotation_flags(s_rotation, &swap_xy, &mirror_x, &mirror_y);

    int32_t x = clamp_coordinate(canonical_x, s_touch_raw_width - 1);
    int32_t y = clamp_coordinate(canonical_y, s_touch_raw_height - 1);
    if (mirror_x) {
        x = (int32_t)s_touch_raw_width - 1 - x;
    }
    if (mirror_y) {
        y = (int32_t)s_touch_raw_height - 1 - y;
    }
    if (swap_xy) {
        const int32_t temporary = x;
        x = y;
        y = temporary;
    }

    *display_x = (uint16_t)x;
    *display_y = (uint16_t)y;
}

static bool touch_calibration_valid(const touch_calibration_t *calibration)
{
    if (!calibration || calibration->version != TOUCH_CALIBRATION_VERSION) {
        return false;
    }
    const int64_t x_span = (int64_t)calibration->x_max - calibration->x_min;
    const int64_t y_span = (int64_t)calibration->y_max - calibration->y_min;
    return x_span >= (int32_t)s_touch_raw_width / 2 &&
           x_span <= (int32_t)s_touch_raw_width * 2 &&
           y_span >= (int32_t)s_touch_raw_height / 2 &&
           y_span <= (int32_t)s_touch_raw_height * 2 &&
           calibration->x_min >= -(int32_t)s_touch_raw_width &&
           calibration->x_max <= (int32_t)s_touch_raw_width * 2 &&
           calibration->y_min >= -(int32_t)s_touch_raw_height &&
           calibration->y_max <= (int32_t)s_touch_raw_height * 2;
}

static bool touch_calibration_supported(void)
{
    return s_touch_driver != ESP_BMS_LVGL_TOUCH_GT1151;
}

static int32_t touch_calibration_map(int32_t value, int32_t minimum, int32_t maximum, int32_t output_max)
{
    const int32_t span = maximum - minimum;
    if (span <= 0) {
        return clamp_coordinate(value, output_max);
    }
    const int64_t scaled = ((int64_t)value - minimum) * output_max;
    return clamp_coordinate((int32_t)(scaled / span), output_max);
}

static void touch_map_points_to_display(esp_lcd_touch_point_data_t *points, uint8_t count)
{
    for (uint8_t index = 0; index < count; ++index) {
        int32_t canonical_x = points[index].x;
        int32_t canonical_y = points[index].y;
        if (s_touch_calibration_valid) {
            canonical_x = touch_calibration_map(canonical_x,
                                                s_touch_calibration.x_min,
                                                s_touch_calibration.x_max,
                                                s_touch_raw_width - 1);
            canonical_y = touch_calibration_map(canonical_y,
                                                s_touch_calibration.y_min,
                                                s_touch_calibration.y_max,
                                                s_touch_raw_height - 1);
        }
        touch_canonical_to_display(canonical_x, canonical_y, &points[index].x, &points[index].y);
    }
}

#if ESP_BMS_PROFILE_TOUCH_GT1151
static esp_bms_lvgl_native_gesture_t gt1151_decode_gesture(uint8_t raw)
{
    switch (raw) {
    case 0xAA:
        return ESP_BMS_LVGL_NATIVE_GESTURE_SWIPE_RIGHT;
    case 0xBB:
        return ESP_BMS_LVGL_NATIVE_GESTURE_SWIPE_LEFT;
    case 0xAB:
        return ESP_BMS_LVGL_NATIVE_GESTURE_SWIPE_DOWN;
    case 0xBA:
        return ESP_BMS_LVGL_NATIVE_GESTURE_SWIPE_UP;
    case 0xCC:
        return ESP_BMS_LVGL_NATIVE_GESTURE_DOUBLE_TAP;
    case 0xC1:
        return ESP_BMS_LVGL_NATIVE_GESTURE_KEY_PREVIOUS;
    case 0xC2:
        return ESP_BMS_LVGL_NATIVE_GESTURE_KEY_NEXT;
    case 0xC4:
        return ESP_BMS_LVGL_NATIVE_GESTURE_KEY_CONFIRM;
    case 0xC8:
        return ESP_BMS_LVGL_NATIVE_GESTURE_KEY_BACK;
    default:
        return ESP_BMS_LVGL_NATIVE_GESTURE_NONE;
    }
}

static void gt1151_capture_gesture(uint8_t raw,
                                   esp_err_t gesture_ret,
                                   uint8_t point_status,
                                   esp_err_t status_ret,
                                   TickType_t now)
{
    if (gesture_ret != ESP_OK) {
        if (s_gt1151_last_error_log_tick == 0 ||
            now - s_gt1151_last_error_log_tick >= pdMS_TO_TICKS(1000)) {
            ESP_LOGW(TAG, "GT1151 gesture read failed: %s", esp_err_to_name(gesture_ret));
            s_gt1151_last_error_log_tick = now;
        }
        return;
    }
    if (raw == 0U) {
        s_gt1151_latched_gesture = 0U;
        return;
    }
    if (raw == s_gt1151_latched_gesture) {
        return;
    }
    s_gt1151_latched_gesture = raw;

    const esp_bms_lvgl_native_gesture_t gesture = gt1151_decode_gesture(raw);
    ESP_LOGI(TAG,
             "GT1151 gesture raw=0x%02x status=%s0x%02x semantic=%u",
             raw,
             status_ret == ESP_OK ? "" : "unavailable/",
             point_status,
             (unsigned)gesture);
    if (gesture == ESP_BMS_LVGL_NATIVE_GESTURE_NONE) {
        return;
    }
    if (s_pending_native_gesture == ESP_BMS_LVGL_NATIVE_GESTURE_NONE) {
        s_pending_native_gesture = gesture;
    } else {
        ESP_LOGW(TAG, "native gesture pending; dropping semantic=%u", (unsigned)gesture);
    }
}
#endif

static uint16_t touch_abs_difference(uint16_t left, uint16_t right)
{
    return left >= right ? left - right : right - left;
}

static uint16_t touch_median3(uint16_t first, uint16_t second, uint16_t third)
{
    if (first > second) {
        const uint16_t temporary = first;
        first = second;
        second = temporary;
    }
    if (second > third) {
        const uint16_t temporary = second;
        second = third;
        third = temporary;
    }
    return first > second ? first : second;
}

static void touch_filter_reset(void)
{
    memset(&s_touch_filter, 0, sizeof(s_touch_filter));
}

static uint16_t touch_filter_spike_limit(TickType_t now)
{
    const TickType_t elapsed_ticks = now - s_touch_filter.accepted_tick;
    const uint32_t elapsed_ms = (uint32_t)pdTICKS_TO_MS(elapsed_ticks);
    const uint32_t limit = TOUCH_FILTER_MIN_SPIKE_DISTANCE +
                           elapsed_ms * TOUCH_FILTER_MAX_SPEED_PX_PER_MS;
    return limit > UINT16_MAX ? UINT16_MAX : (uint16_t)limit;
}

static bool touch_filter_is_spike(uint16_t x, uint16_t y, uint16_t limit)
{
    const uint32_t distance = (uint32_t)touch_abs_difference(x, s_touch_filter.accepted_x) +
                              (uint32_t)touch_abs_difference(y, s_touch_filter.accepted_y);
    return distance > limit;
}

static void touch_filter_push(uint16_t x, uint16_t y)
{
    if (s_touch_filter.count < TOUCH_FILTER_HISTORY_COUNT) {
        s_touch_filter.x[s_touch_filter.count] = x;
        s_touch_filter.y[s_touch_filter.count] = y;
        s_touch_filter.count++;
        return;
    }

    s_touch_filter.x[0] = s_touch_filter.x[1];
    s_touch_filter.x[1] = s_touch_filter.x[2];
    s_touch_filter.x[2] = x;
    s_touch_filter.y[0] = s_touch_filter.y[1];
    s_touch_filter.y[1] = s_touch_filter.y[2];
    s_touch_filter.y[2] = y;
}

static touch_filter_result_t touch_filter_apply(esp_lcd_touch_point_data_t *point, TickType_t now)
{
    if (!s_touch_filter.pressed) {
        touch_filter_reset();
        s_touch_filter.pressed = true;
        s_touch_filter.candidate_x = point->x;
        s_touch_filter.candidate_y = point->y;
        if (s_touch && s_touch->config.int_gpio_num != GPIO_NUM_NC) {
            s_touch_filter.reported = true;
            s_touch_filter.accepted_x = point->x;
            s_touch_filter.accepted_y = point->y;
            s_touch_filter.accepted_point = *point;
            s_touch_filter.accepted_point_valid = true;
            s_touch_filter.accepted_tick = now;
            touch_filter_push(point->x, point->y);
            return TOUCH_FILTER_ACCEPT;
        }
        return TOUCH_FILTER_HOLD;
    }

    if (!s_touch_filter.reported) {
        const uint32_t candidate_distance =
            (uint32_t)touch_abs_difference(point->x, s_touch_filter.candidate_x) +
            (uint32_t)touch_abs_difference(point->y, s_touch_filter.candidate_y);
        if (candidate_distance > TOUCH_FILTER_PRESS_STABILITY_DISTANCE) {
            s_touch_filter.candidate_x = point->x;
            s_touch_filter.candidate_y = point->y;
            return TOUCH_FILTER_HOLD;
        }

        s_touch_filter.reported = true;
        s_touch_filter.accepted_x = point->x;
        s_touch_filter.accepted_y = point->y;
        s_touch_filter.accepted_point = *point;
        s_touch_filter.accepted_point_valid = true;
        s_touch_filter.accepted_tick = now;
        touch_filter_push(s_touch_filter.candidate_x, s_touch_filter.candidate_y);
        touch_filter_push(point->x, point->y);
        return TOUCH_FILTER_ACCEPT;
    }

    const uint16_t limit = touch_filter_spike_limit(now);
    const bool spike = touch_filter_is_spike(point->x, point->y, limit);
    if (spike && (!s_touch_filter.candidate_pending ||
                  touch_abs_difference(point->x, s_touch_filter.candidate_x) +
                          touch_abs_difference(point->y, s_touch_filter.candidate_y) > limit)) {
        s_touch_filter.candidate_x = point->x;
        s_touch_filter.candidate_y = point->y;
        s_touch_filter.candidate_pending = true;
        if (s_touch_filter.accepted_point_valid) {
            *point = s_touch_filter.accepted_point;
        }
        return TOUCH_FILTER_REJECTED_SPIKE;
    }

    if (spike) {
        s_touch_filter.count = 0;
        touch_filter_push(s_touch_filter.candidate_x, s_touch_filter.candidate_y);
    }
    s_touch_filter.candidate_pending = false;
    touch_filter_push(point->x, point->y);
    if (s_touch_filter.count == TOUCH_FILTER_HISTORY_COUNT) {
        point->x = touch_median3(s_touch_filter.x[0], s_touch_filter.x[1], s_touch_filter.x[2]);
        point->y = touch_median3(s_touch_filter.y[0], s_touch_filter.y[1], s_touch_filter.y[2]);
    }
    s_touch_filter.accepted_x = point->x;
    s_touch_filter.accepted_y = point->y;
    s_touch_filter.accepted_point = *point;
    s_touch_filter.accepted_point_valid = true;
    s_touch_filter.accepted_tick = now;
    return TOUCH_FILTER_ACCEPT;
}

static bool touch_calibration_axis(const int32_t observed[TOUCH_CALIBRATION_POINT_COUNT],
                                   const int32_t target[TOUCH_CALIBRATION_POINT_COUNT],
                                   int32_t coordinate_max,
                                   int32_t *minimum,
                                   int32_t *maximum)
{
    int32_t observed_low = 0;
    int32_t observed_high = 0;
    int32_t target_low = 0;
    int32_t target_high = 0;
    uint8_t low_count = 0;
    uint8_t high_count = 0;

    for (uint8_t index = 0; index < TOUCH_CALIBRATION_POINT_COUNT; ++index) {
        if (target[index] < coordinate_max / 2) {
            observed_low += observed[index];
            target_low += target[index];
            low_count++;
        } else {
            observed_high += observed[index];
            target_high += target[index];
            high_count++;
        }
    }
    if (low_count != 2U || high_count != 2U) {
        return false;
    }

    observed_low /= low_count;
    observed_high /= high_count;
    target_low /= low_count;
    target_high /= high_count;
    const int32_t observed_span = observed_high - observed_low;
    const int32_t target_span = target_high - target_low;
    if (observed_span < coordinate_max / 3 || target_span < coordinate_max / 3) {
        return false;
    }

    *minimum = observed_low - (int32_t)(((int64_t)target_low * observed_span) / target_span);
    *maximum = *minimum + (int32_t)(((int64_t)coordinate_max * observed_span) / target_span);
    return *maximum > *minimum;
}

static esp_err_t touch_calibration_save(const touch_calibration_t *calibration)
{
    nvs_handle_t handle = 0;
    ESP_RETURN_ON_ERROR(nvs_open(TOUCH_CALIBRATION_NVS_NAMESPACE, NVS_READWRITE, &handle),
                        TAG, "open touch calibration NVS failed");
    esp_err_t ret = nvs_set_blob(handle,
                                 TOUCH_CALIBRATION_NVS_KEY,
                                 calibration,
                                 sizeof(*calibration));
    if (ret == ESP_OK) {
        ret = nvs_commit(handle);
    }
    nvs_close(handle);
    return ret;
}

static void touch_calibration_restore_previous(void)
{
    s_touch_calibration = s_touch_calibration_session.previous;
    s_touch_calibration_valid = s_touch_calibration_session.previous_valid;
    memset(&s_touch_calibration_session, 0, sizeof(s_touch_calibration_session));
}

static bool psram_can_hold_lvgl_buffers(size_t required_buffer_bytes,
                                        bool require_double_buffer,
                                        size_t *free_out,
                                        size_t *largest_out)
{
    const uint32_t psram_caps = MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT;
    const size_t psram_free = heap_caps_get_free_size(psram_caps);
    const size_t psram_largest = heap_caps_get_largest_free_block(psram_caps);
    if (free_out) {
        *free_out = psram_free;
    }
    if (largest_out) {
        *largest_out = psram_largest;
    }

#if CONFIG_SPIRAM
    const size_t buffer_count = require_double_buffer ? 2U : 1U;
    return psram_largest >= required_buffer_bytes &&
           psram_free >= required_buffer_bytes * buffer_count;
#else
    (void)required_buffer_bytes;
    (void)require_double_buffer;
    return false;
#endif
}

static uint16_t logical_hres(const esp_bms_lvgl_bridge_config_t *config)
{
    switch (config->rotation) {
    case ESP_BMS_DISPLAY_ROTATION_LANDSCAPE:
    case ESP_BMS_DISPLAY_ROTATION_INVERTED_LANDSCAPE:
        return config->physical_height;
    case ESP_BMS_DISPLAY_ROTATION_PORTRAIT:
    case ESP_BMS_DISPLAY_ROTATION_INVERTED_PORTRAIT:
    default:
        return config->physical_width;
    }
}

static uint16_t logical_vres(const esp_bms_lvgl_bridge_config_t *config)
{
    switch (config->rotation) {
    case ESP_BMS_DISPLAY_ROTATION_LANDSCAPE:
    case ESP_BMS_DISPLAY_ROTATION_INVERTED_LANDSCAPE:
        return config->physical_width;
    case ESP_BMS_DISPLAY_ROTATION_PORTRAIT:
    case ESP_BMS_DISPLAY_ROTATION_INVERTED_PORTRAIT:
    default:
        return config->physical_height;
    }
}

static void rotation_flags(esp_bms_display_rotation_t rotation, bool *swap_xy, bool *mirror_x, bool *mirror_y)
{
    switch (rotation) {
    case ESP_BMS_DISPLAY_ROTATION_LANDSCAPE:
        *swap_xy = true;
        *mirror_x = true;
        *mirror_y = false;
        break;
    case ESP_BMS_DISPLAY_ROTATION_INVERTED_PORTRAIT:
        *swap_xy = false;
        *mirror_x = true;
        *mirror_y = true;
        break;
    case ESP_BMS_DISPLAY_ROTATION_INVERTED_LANDSCAPE:
        *swap_xy = true;
        *mirror_x = false;
        *mirror_y = true;
        break;
    case ESP_BMS_DISPLAY_ROTATION_PORTRAIT:
    default:
        *swap_xy = false;
        *mirror_x = false;
        *mirror_y = false;
        break;
    }
}

static void panel_rotation_flags(esp_bms_display_rotation_t rotation,
                                 bool *swap_xy,
                                 bool *mirror_x,
                                 bool *mirror_y)
{
    rotation_flags(rotation, swap_xy, mirror_x, mirror_y);
    *mirror_x = *mirror_x != s_panel_mirror_x;
}

static void touch_rotation_flags(esp_bms_display_rotation_t rotation, bool *swap_xy, bool *mirror_x, bool *mirror_y)
{
    /* 方向变化以板型的横屏为基准。驱动坐标先镜像再交换，
     * 因此要把横屏轴上的镜像换算回触摸控制器的原始轴。 */
    const bool landscape_mirror_x = rotation == ESP_BMS_DISPLAY_ROTATION_INVERTED_PORTRAIT ||
                                    rotation == ESP_BMS_DISPLAY_ROTATION_INVERTED_LANDSCAPE;
    const bool landscape_mirror_y = rotation == ESP_BMS_DISPLAY_ROTATION_PORTRAIT ||
                                    rotation == ESP_BMS_DISPLAY_ROTATION_INVERTED_LANDSCAPE;
    const bool portrait = rotation == ESP_BMS_DISPLAY_ROTATION_PORTRAIT ||
                          rotation == ESP_BMS_DISPLAY_ROTATION_INVERTED_PORTRAIT;
    *swap_xy = s_touch_base_swap_xy != portrait;
    *mirror_x = s_touch_base_mirror_x != (s_touch_base_swap_xy ? landscape_mirror_y : landscape_mirror_x);
    *mirror_y = s_touch_base_mirror_y != (s_touch_base_swap_xy ? landscape_mirror_x : landscape_mirror_y);
}

static esp_err_t configure_backlight(gpio_num_t pin, int on_level)
{
    s_backlight_pin = pin;
    s_backlight_pwm_ready = false;
    if (s_xl9555_backlight) {
#if CONFIG_ESP_BMS_LVGL_BRIDGE_BACKLIGHT_DIMMING
        return configure_xl9555_backlight_pwm();
#else
        return xl9555_set_backlight(true);
#endif
    }
    if (pin == GPIO_NUM_NC) {
        return ESP_OK;
    }

    const ledc_timer_config_t timer_config = {
        .speed_mode = BACKLIGHT_PWM_MODE,
        .duty_resolution = LEDC_TIMER_10_BIT,
        .timer_num = BACKLIGHT_PWM_TIMER,
        .freq_hz = BACKLIGHT_PWM_FREQ_HZ,
        .clk_cfg = LEDC_AUTO_CLK,
    };
    ESP_RETURN_ON_ERROR(ledc_timer_config(&timer_config), TAG, "configure backlight PWM timer failed");

    const ledc_channel_config_t channel_config = {
        .gpio_num = pin,
        .speed_mode = BACKLIGHT_PWM_MODE,
        .channel = BACKLIGHT_PWM_CHANNEL,
        .intr_type = LEDC_INTR_DISABLE,
        .timer_sel = BACKLIGHT_PWM_TIMER,
        .duty = 0,
        .hpoint = 0,
        .sleep_mode = LEDC_SLEEP_MODE_NO_ALIVE_NO_PD,
        .flags = {
            .output_invert = on_level ? 0 : 1,
        },
    };
    ESP_RETURN_ON_ERROR(ledc_channel_config(&channel_config), TAG, "configure backlight PWM channel failed");
    s_backlight_pwm_ready = true;
    return ESP_OK;
}

esp_err_t esp_bms_lvgl_bridge_set_brightness(uint8_t percent)
{
    if (s_xl9555_backlight) {
#if CONFIG_ESP_BMS_LVGL_BRIDGE_BACKLIGHT_DIMMING
        atomic_store(&s_xl9555_brightness_percent, percent > 100U ? 100U : percent);
        (void)xTaskNotify(s_xl9555_backlight_task, XL9555_BACKLIGHT_NOTIFY_UPDATE, eSetBits);
        return ESP_OK;
#else
        return xl9555_set_backlight(percent > 0U);
#endif
    }
    if (s_backlight_pin == GPIO_NUM_NC) {
        return ESP_OK;
    }
    ESP_RETURN_ON_FALSE(s_backlight_pwm_ready, ESP_ERR_INVALID_STATE, TAG, "backlight PWM is not configured");

    if (percent > 100U) {
        percent = 100U;
    }
    const uint32_t duty = (BACKLIGHT_PWM_DUTY_MAX * (uint32_t)percent + 50U) / 100U;
    esp_err_t ret = ledc_set_duty(BACKLIGHT_PWM_MODE, BACKLIGHT_PWM_CHANNEL, duty);
    if (ret != ESP_OK) {
        return ret;
    }
    return ledc_update_duty(BACKLIGHT_PWM_MODE, BACKLIGHT_PWM_CHANNEL);
}

static esp_err_t set_backlight(gpio_num_t pin, int level)
{
    if (pin == GPIO_NUM_NC) {
        return ESP_OK;
    }
    return esp_bms_lvgl_bridge_set_brightness(level ? 100U : 0U);
}

static void reset_touch_after_rotation(void)
{
    if (!s_touch) {
        return;
    }

    s_touch_wait_for_release |= s_touch_filter.pressed;
    touch_filter_reset();
    s_touch_was_pressed = false;
    s_cast_touch_hold_valid = false;
    s_pending_native_gesture = ESP_BMS_LVGL_NATIVE_GESTURE_NONE;
    if (s_touch_indev && !s_cast_mode) {
        lv_indev_reset(s_touch_indev, NULL);
        /* IRQ 模式在下一个硬件中断前会返回上一个采样点。 */
        (void)esp_lv_adapter_touch_notify_interrupt(s_touch_indev);
    }
    ESP_LOGI(TAG, "touch rotation=%u, cached points cleared", (unsigned)s_rotation);
}

esp_err_t esp_bms_lvgl_bridge_set_rotation(esp_bms_display_rotation_t rotation)
{
    ESP_RETURN_ON_FALSE(s_initialized, ESP_ERR_INVALID_STATE, TAG, "bridge is not initialized");
    if (s_rotation == rotation) {
        return ESP_OK;
    }

    bool swap_xy = false;
    bool mirror_x = false;
    bool mirror_y = false;
    panel_rotation_flags(rotation, &swap_xy, &mirror_x, &mirror_y);
    ESP_RETURN_ON_ERROR(esp_lcd_panel_swap_xy(s_panel, swap_xy), TAG, "set panel swap_xy failed");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_mirror(s_panel, mirror_x, mirror_y), TAG, "set panel mirror failed");
    s_rotation = rotation;
    reset_touch_after_rotation();
    if (s_display) {
        const uint16_t hres = (rotation == ESP_BMS_DISPLAY_ROTATION_LANDSCAPE ||
                               rotation == ESP_BMS_DISPLAY_ROTATION_INVERTED_LANDSCAPE)
                                  ? s_physical_height
                                  : s_physical_width;
        const uint16_t vres = (rotation == ESP_BMS_DISPLAY_ROTATION_LANDSCAPE ||
                               rotation == ESP_BMS_DISPLAY_ROTATION_INVERTED_LANDSCAPE)
                                  ? s_physical_width
                                  : s_physical_height;
        lv_display_set_resolution(s_display, hres, vres);
        lv_obj_t *const active_screen = lv_display_get_screen_active(s_display);
        if (active_screen) {
            lv_obj_invalidate(active_screen);
        }
    }
    return ESP_OK;
}

esp_err_t esp_bms_lvgl_bridge_get_logical_resolution(esp_bms_display_rotation_t rotation,
                                                      uint16_t *width,
                                                      uint16_t *height)
{
    ESP_RETURN_ON_FALSE(width && height, ESP_ERR_INVALID_ARG, TAG, "resolution outputs are required");
    ESP_RETURN_ON_FALSE(s_initialized && s_display, ESP_ERR_INVALID_STATE, TAG,
                        "bridge is not initialized");

    switch (rotation) {
    case ESP_BMS_DISPLAY_ROTATION_PORTRAIT:
    case ESP_BMS_DISPLAY_ROTATION_INVERTED_PORTRAIT:
        *width = s_physical_width;
        *height = s_physical_height;
        return ESP_OK;
    case ESP_BMS_DISPLAY_ROTATION_LANDSCAPE:
    case ESP_BMS_DISPLAY_ROTATION_INVERTED_LANDSCAPE:
        *width = s_physical_height;
        *height = s_physical_width;
        return ESP_OK;
    default:
        return ESP_ERR_INVALID_ARG;
    }
}

esp_err_t esp_bms_lvgl_bridge_pause_for_cast(void)
{
    ESP_RETURN_ON_FALSE(s_initialized && s_display, ESP_ERR_INVALID_STATE, TAG,
                        "bridge is not initialized");
    ESP_RETURN_ON_FALSE(!s_cast_mode && !s_cast_adapter_paused,
                        ESP_ERR_INVALID_STATE,
                        TAG,
                        "cast mode is already prepared");

    ESP_RETURN_ON_ERROR(esp_lv_adapter_pause(-1), TAG, "pause LVGL adapter failed");
    s_cast_adapter_paused = true;
    return ESP_OK;
}

esp_err_t esp_bms_lvgl_bridge_enter_cast(void)
{
    ESP_RETURN_ON_FALSE(s_initialized && s_display, ESP_ERR_INVALID_STATE, TAG,
                        "bridge is not initialized");
    ESP_RETURN_ON_FALSE(!s_cast_mode, ESP_ERR_INVALID_STATE, TAG, "cast mode is already active");
    ESP_RETURN_ON_FALSE(s_cast_adapter_paused, ESP_ERR_INVALID_STATE, TAG,
                        "LVGL adapter is not paused for cast");

    s_cast_frame_buffer_bytes = (size_t)s_physical_width * s_physical_height * sizeof(uint16_t);
    s_cast_frame_buffer = heap_caps_aligned_alloc(CAST_FRAME_BUFFER_ALIGNMENT,
                                                  s_cast_frame_buffer_bytes,
                                                  MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    ESP_RETURN_ON_FALSE(s_cast_frame_buffer, ESP_ERR_NO_MEM, TAG,
                        "allocate cast RGB565 frame buffer failed");

    if (s_touch_indev) {
        lv_indev_reset(s_touch_indev, NULL);
        lv_indev_enable(s_touch_indev, false);
    }
    s_cast_touch_hold_valid = false;
    cast_trail_reset();

    const esp_err_t ret = esp_lv_adapter_set_dummy_draw(s_display, true);
    if (ret != ESP_OK) {
        heap_caps_free(s_cast_frame_buffer);
        s_cast_frame_buffer = NULL;
        s_cast_frame_buffer_bytes = 0U;
        if (s_touch_indev) {
            lv_indev_reset(s_touch_indev, NULL);
            lv_indev_enable(s_touch_indev, true);
        }
        return ret;
    }

    s_cast_mode = true;
    return ESP_OK;
}

esp_err_t esp_bms_lvgl_bridge_exit_cast(void)
{
    ESP_RETURN_ON_FALSE(s_initialized && s_display, ESP_ERR_INVALID_STATE, TAG,
                        "bridge is not initialized");
    ESP_RETURN_ON_FALSE(s_cast_mode, ESP_ERR_INVALID_STATE, TAG, "cast mode is not active");
    ESP_RETURN_ON_FALSE(s_cast_adapter_paused, ESP_ERR_INVALID_STATE, TAG,
                        "LVGL adapter is not paused for cast");

    cast_close_decoder();
    ESP_RETURN_ON_ERROR(esp_lv_adapter_set_dummy_draw(s_display, false), TAG,
                        "disable dummy draw failed");
    if (s_touch_indev) {
        lv_indev_reset(s_touch_indev, NULL);
        lv_indev_enable(s_touch_indev, true);
    }
    s_cast_touch_hold_valid = false;
    cast_trail_reset();

    s_cast_mode = false;
    heap_caps_free(s_cast_frame_buffer);
    s_cast_frame_buffer = NULL;
    s_cast_frame_buffer_bytes = 0U;
    return ESP_OK;
}

esp_err_t esp_bms_lvgl_bridge_resume_after_cast(void)
{
    ESP_RETURN_ON_FALSE(s_initialized && s_display, ESP_ERR_INVALID_STATE, TAG,
                        "bridge is not initialized");
    ESP_RETURN_ON_FALSE(s_cast_adapter_paused && !s_cast_mode,
                        ESP_ERR_INVALID_STATE,
                        TAG,
                        "cast mode is not ready to resume");

    ESP_RETURN_ON_ERROR(esp_lv_adapter_resume(), TAG, "resume LVGL adapter failed");
    s_cast_adapter_paused = false;
    return ESP_OK;
}

static esp_err_t touch_read_with_diagnostics(esp_lcd_touch_handle_t tp,
                                             esp_lcd_touch_point_data_t *points,
                                             uint8_t *count,
                                             uint8_t max_count,
                                             void *user_ctx)
{
    (void)user_ctx;
    if (count) {
        *count = 0;
    }

    const TickType_t now = xTaskGetTickCount();
    if (!s_touch_read_callback_logged) {
        ESP_LOGI(TAG, "touch read callback active");
        s_touch_read_callback_logged = true;
    }

#if ESP_BMS_PROFILE_TOUCH_GT1151
    uint8_t gt1151_status = 0;
    const esp_err_t gt1151_status_ret =
        esp_lcd_panel_io_rx_param(s_touch_io,
                                  GT1151_POINT_STATUS_REGISTER,
                                  &gt1151_status,
                                  sizeof(gt1151_status));
    if (esp_bms_lvgl_bridge_native_gestures_supported()) {
        uint8_t gt1151_gesture = 0;
        const esp_err_t gt1151_gesture_ret =
            esp_lcd_panel_io_rx_param(s_touch_io,
                                      GT1151_GESTURE_REGISTER,
                                      &gt1151_gesture,
                                      sizeof(gt1151_gesture));
        gt1151_capture_gesture(gt1151_gesture,
                               gt1151_gesture_ret,
                               gt1151_status,
                               gt1151_status_ret,
                               now);
    }
    /* A clear buffer-ready bit means the GT1151 coordinate data is invalid, not released.
     * This hold logic must stay independent of the optional 0x814C gesture path: with
     * polling or IRQ reads, the controller refreshes coordinates periodically and the
     * ready bit is clear between frames while the finger is still down. */
    if (gt1151_status_ret == ESP_OK &&
        (gt1151_status & GT1151_POINT_STATUS_READY_BIT) == 0U) {
        if (s_touch_wait_for_release) {
            return ESP_OK;
        }
        if (s_touch_filter.accepted_point_valid && points && count && max_count > 0U) {
            points[0] = s_touch_filter.accepted_point;
            *count = 1U;
            return ESP_OK;
        }
    }
#endif

    esp_err_t ret = esp_lcd_touch_read_data(tp);
    if (ret != ESP_OK) {
        const bool was_pressed = s_touch_filter.pressed;
        touch_filter_reset();
        if (s_touch_last_log_tick == 0 ||
            now - s_touch_last_log_tick >= pdMS_TO_TICKS(1000)) {
            ESP_LOGW(TAG, "touch read failed: %s%s",
                     esp_err_to_name(ret),
                     was_pressed ? "; forcing release" : "");
            s_touch_last_log_tick = now;
        }
        return ret;
    }

    ret = esp_lcd_touch_get_data(tp, points, count, max_count);
    if (ret != ESP_OK) {
        const bool was_pressed = s_touch_filter.pressed;
        touch_filter_reset();
        if (s_touch_last_log_tick == 0 ||
            now - s_touch_last_log_tick >= pdMS_TO_TICKS(1000)) {
            ESP_LOGW(TAG, "touch data failed: %s%s",
                     esp_err_to_name(ret),
                     was_pressed ? "; forcing release" : "");
            s_touch_last_log_tick = now;
        }
        return ret;
    }

    if (s_touch_wait_for_release && count) {
        s_touch_wait_for_release = *count != 0U;
        *count = 0;
        return ESP_OK;
    }

    if (count && *count > 0U) {
        touch_map_points_to_display(points, *count);
        const touch_filter_result_t filter_result = touch_filter_apply(&points[0], now);
        if (filter_result == TOUCH_FILTER_HOLD) {
            *count = 0;
        } else if (filter_result == TOUCH_FILTER_REJECTED_SPIKE &&
            (s_touch_last_filter_log_tick == 0 ||
             now - s_touch_last_filter_log_tick >= pdMS_TO_TICKS(TOUCH_FILTER_LOG_INTERVAL_MS))) {
            ESP_LOGW(TAG, "touch spike rejected candidate=%u,%u held=%u,%u",
                     (unsigned)s_touch_filter.candidate_x,
                     (unsigned)s_touch_filter.candidate_y,
                     (unsigned)points[0].x,
                     (unsigned)points[0].y);
            s_touch_last_filter_log_tick = now;
        }
    } else {
        touch_filter_reset();
    }

    const bool pressed = count && *count > 0U;
    if (pressed) {
        if (!s_touch_was_pressed ||
            s_touch_last_log_tick == 0 ||
            now - s_touch_last_log_tick >= pdMS_TO_TICKS(300)) {
            ESP_LOGI(TAG, "touch sample accepted count=%u x=%u y=%u strength=%u",
                     (unsigned)*count,
                     (unsigned)points[0].x,
                     (unsigned)points[0].y,
                     (unsigned)points[0].strength);
            s_touch_last_log_tick = now;
        }
        s_touch_was_pressed = true;
    } else if (s_touch_was_pressed) {
        ESP_LOGI(TAG, "touch released");
        s_touch_was_pressed = false;
        s_touch_last_log_tick = now;
    }

    return ESP_OK;
}

/* ---- Cast touch feedback overlay ---- */

static void cast_trail_reset(void)
{
    taskENTER_CRITICAL(&s_cast_trail_lock);
    s_cast_trail_count = 0U;
    s_cast_trail_next = 0U;
    taskEXIT_CRITICAL(&s_cast_trail_lock);
    s_cast_touch_down = false;
    s_cast_touch_down_us = 0;
}

static void cast_trail_push(uint16_t x, uint16_t y, int64_t now_us)
{
    taskENTER_CRITICAL(&s_cast_trail_lock);
    s_cast_trail[s_cast_trail_next].x = x;
    s_cast_trail[s_cast_trail_next].y = y;
    s_cast_trail[s_cast_trail_next].at_us = now_us;
    s_cast_trail_next = (uint8_t)((s_cast_trail_next + 1U) % CAST_TRAIL_POINTS);
    if (s_cast_trail_count < CAST_TRAIL_POINTS) {
        ++s_cast_trail_count;
    }
    taskEXIT_CRITICAL(&s_cast_trail_lock);
}

/* Copies the trail oldest-first so the painter can walk it without holding the lock. */
static uint8_t cast_trail_snapshot(cast_trail_point_t *out)
{
    uint8_t count = 0U;
    taskENTER_CRITICAL(&s_cast_trail_lock);
    count = s_cast_trail_count;
    for (uint8_t index = 0U; index < count; ++index) {
        const uint8_t slot =
            (uint8_t)((s_cast_trail_next + CAST_TRAIL_POINTS - count + index) % CAST_TRAIL_POINTS);
        out[index] = s_cast_trail[slot];
    }
    taskEXIT_CRITICAL(&s_cast_trail_lock);
    return count;
}

static void cast_overlay_plot(uint16_t *buffer,
                              uint16_t width,
                              uint16_t height,
                              int x,
                              int y,
                              uint16_t color)
{
    if (!buffer || x < 0 || y < 0 || x >= (int)width || y >= (int)height) {
        return;
    }
    /* The JPEG decoder writes RGB565 big-endian, so swap for this little-endian target. */
    buffer[(size_t)y * width + (size_t)x] = (uint16_t)((color >> 8) | (color << 8));
}

static uint16_t cast_overlay_fade(uint16_t color, uint32_t remain_us, uint32_t total_us)
{
    if (total_us == 0U) {
        return color;
    }
    const uint32_t red = (uint32_t)((color >> 11) & 0x1FU) * remain_us / total_us;
    const uint32_t green = (uint32_t)((color >> 5) & 0x3FU) * remain_us / total_us;
    const uint32_t blue = (uint32_t)(color & 0x1FU) * remain_us / total_us;
    return (uint16_t)((red << 11) | (green << 5) | blue);
}

static void cast_overlay_line(uint16_t *buffer,
                              uint16_t width,
                              uint16_t height,
                              int x0,
                              int y0,
                              int x1,
                              int y1,
                              uint16_t color)
{
    const int dx = x1 > x0 ? x1 - x0 : x0 - x1;
    const int dy = y1 > y0 ? y0 - y1 : y1 - y0;
    const int step_x = x0 < x1 ? 1 : -1;
    const int step_y = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    while (true) {
        cast_overlay_plot(buffer, width, height, x0, y0, color);
        if (x0 == x1 && y0 == y1) {
            break;
        }
        const int err2 = 2 * err;
        if (err2 >= dy) {
            err += dy;
            x0 += step_x;
        }
        if (err2 <= dx) {
            err += dx;
            y0 += step_y;
        }
    }
}

static void cast_overlay_dot(uint16_t *buffer,
                             uint16_t width,
                             uint16_t height,
                             int center_x,
                             int center_y,
                             int radius,
                             uint16_t color)
{
    for (int offset_y = -radius; offset_y <= radius; ++offset_y) {
        for (int offset_x = -radius; offset_x <= radius; ++offset_x) {
            if (offset_x * offset_x + offset_y * offset_y <= radius * radius) {
                cast_overlay_plot(buffer,
                                  width,
                                  height,
                                  center_x + offset_x,
                                  center_y + offset_y,
                                  color);
            }
        }
    }
}

/* Paints the recent touch trail and the current contact point over one decoded frame. */
static void cast_overlay_touch(uint8_t *buffer, uint16_t width, uint16_t height, unsigned scale)
{
    if (!buffer || width == 0U || height == 0U) {
        return;
    }
    /* The frame buffer is RGB565_BE; the alignment from heap_caps_aligned_alloc holds. */
    uint16_t *const pixels = (uint16_t *)buffer;
    cast_trail_point_t points[CAST_TRAIL_POINTS];
    const uint8_t count = cast_trail_snapshot(points);
    if (count == 0U) {
        return;
    }

    const int64_t now_us = esp_timer_get_time();
    int previous_x = -1;
    int previous_y = -1;
    int last_x = -1;
    int last_y = -1;
    for (uint8_t index = 0U; index < count; ++index) {
        const int64_t age_us = now_us - points[index].at_us;
        if (age_us < 0 || age_us > CAST_TRAIL_TTL_US) {
            previous_x = -1;
            continue;
        }
        const uint16_t color =
            cast_overlay_fade(CAST_TRAIL_RGB565,
                              (uint32_t)(CAST_TRAIL_TTL_US - age_us),
                              (uint32_t)CAST_TRAIL_TTL_US);
        const int x = points[index].x / scale;
        const int y = points[index].y / scale;
        if (previous_x >= 0) {
            cast_overlay_line(pixels,
                              width,
                              height,
                              previous_x,
                              previous_y,
                              x,
                              y,
                              color);
        }
        previous_x = x;
        previous_y = y;
        last_x = x;
        last_y = y;
    }
    if (last_x < 0) {
        return;
    }

    /* The contact dot turns red while a long press is on its way to ending the cast. */
    const bool long_press =
        s_cast_touch_down && (now_us - s_cast_touch_down_us) >= CAST_LONGPRESS_HINT_US;
    cast_overlay_dot(pixels,
                     width,
                     height,
                     last_x,
                     last_y,
                     CAST_TOUCH_DOT_RADIUS,
                     long_press ? CAST_LONGPRESS_RGB565 : CAST_TRAIL_RGB565);
}

static void cast_touch_mark_pressed(uint16_t x, uint16_t y)
{
    const int64_t now_us = esp_timer_get_time();
    if (!s_cast_touch_down) {
        s_cast_touch_down = true;
        s_cast_touch_down_us = now_us;
    }
    cast_trail_push(x, y, now_us);
}

static void cast_touch_mark_released(void)
{
    s_cast_touch_down = false;
    s_cast_touch_down_us = 0;
}

esp_err_t esp_bms_lvgl_bridge_read_cast_touch(uint16_t *x, uint16_t *y, bool *pressed)
{
    ESP_RETURN_ON_FALSE(x && y && pressed, ESP_ERR_INVALID_ARG, TAG,
                        "cast touch outputs are required");
    *pressed = false;
    ESP_RETURN_ON_FALSE(s_cast_mode, ESP_ERR_INVALID_STATE, TAG, "cast mode is not active");
    ESP_RETURN_ON_FALSE(s_touch, ESP_ERR_INVALID_STATE, TAG, "touch controller is unavailable");

#if ESP_BMS_PROFILE_TOUCH_GT1151
    /* Mirror the LVGL hold rule: a cleared ready bit means "no fresh sample", not
     * "finger released", so keep reporting the last accepted point while held. */
    uint8_t gt1151_status = 0;
    const esp_err_t gt1151_status_ret =
        esp_lcd_panel_io_rx_param(s_touch_io,
                                  GT1151_POINT_STATUS_REGISTER,
                                  &gt1151_status,
                                  sizeof(gt1151_status));
    if (gt1151_status_ret == ESP_OK &&
        (gt1151_status & GT1151_POINT_STATUS_READY_BIT) == 0U && s_cast_touch_hold_valid) {
        *x = s_cast_touch_hold.x;
        *y = s_cast_touch_hold.y;
        *pressed = true;
        cast_touch_mark_pressed(*x, *y);
        return ESP_OK;
    }
#endif

    esp_err_t ret = esp_lcd_touch_read_data(s_touch);
    if (ret != ESP_OK) {
        s_cast_touch_hold_valid = false;
        cast_touch_mark_released();
        return ret;
    }
    esp_lcd_touch_point_data_t points[1] = { 0 };
    uint8_t count = 0;
    ret = esp_lcd_touch_get_data(s_touch, points, &count, 1);
    if (ret != ESP_OK) {
        s_cast_touch_hold_valid = false;
        cast_touch_mark_released();
        return ret;
    }
    if (count == 0U) {
        s_cast_touch_hold_valid = false;
        cast_touch_mark_released();
        return ESP_OK;
    }

    touch_map_points_to_display(points, count);
    s_cast_touch_hold = points[0];
    s_cast_touch_hold_valid = true;
    *x = points[0].x;
    *y = points[0].y;
    *pressed = true;
    cast_touch_mark_pressed(*x, *y);
    return ESP_OK;
}

static esp_lcd_touch_config_t make_touch_config(const esp_bms_lvgl_bridge_config_t *config)
{
    s_touch_base_swap_xy = config->touch_swap_xy;
    s_touch_base_mirror_x = config->touch_mirror_x;
    s_touch_base_mirror_y = config->touch_mirror_y;

    /* 控制器始终输出同一原始坐标系，供方向转换和持久化校准共用。 */
    s_touch_raw_width = s_touch_base_swap_xy ? config->physical_width : config->physical_height;
    s_touch_raw_height = s_touch_base_swap_xy ? config->physical_height : config->physical_width;
    return (esp_lcd_touch_config_t) {
        .x_max = s_touch_raw_width,
        .y_max = s_touch_raw_height,
        .rst_gpio_num = config->pin_touch_reset,
        .int_gpio_num = config->touch_use_irq ? config->pin_touch_irq : GPIO_NUM_NC,
        .levels = {
            .reset = config->touch_reset_level,
            .interrupt = config->touch_irq_level,
        },
    };
}

static esp_err_t register_touch(const esp_bms_lvgl_bridge_config_t *config)
{
    esp_lv_adapter_touch_config_t adapter_touch_config =
        ESP_LV_ADAPTER_TOUCH_DEFAULT_CONFIG(s_display, s_touch);
    adapter_touch_config.callbacks.custom_touch_read = touch_read_with_diagnostics;
    s_touch_indev = esp_lv_adapter_register_touch(&adapter_touch_config);
    ESP_RETURN_ON_FALSE(s_touch_indev, ESP_FAIL, TAG, "register LVGL touch failed");
    ESP_LOGI(TAG, "touch initialized driver=%d irq=%s", config->touch_driver,
             config->touch_use_irq ? "enabled" : "polling");
    return ESP_OK;
}

#if ESP_BMS_PROFILE_TOUCH_XPT2046
static esp_err_t init_touch_xpt2046(const esp_bms_lvgl_bridge_config_t *config)
{
    ESP_RETURN_ON_FALSE(config->pin_touch_sclk != GPIO_NUM_NC &&
                            config->pin_touch_mosi != GPIO_NUM_NC &&
                            config->pin_touch_miso != GPIO_NUM_NC &&
                            config->pin_touch_cs != GPIO_NUM_NC,
                        ESP_ERR_INVALID_ARG, TAG, "XPT2046 pins are incomplete");
    const spi_bus_config_t touch_bus_config = {
        .sclk_io_num = config->pin_touch_sclk,
        .mosi_io_num = config->pin_touch_mosi,
        .miso_io_num = config->pin_touch_miso,
        .quadwp_io_num = GPIO_NUM_NC,
        .quadhd_io_num = GPIO_NUM_NC,
        .max_transfer_sz = 256,
    };
    ESP_RETURN_ON_ERROR(spi_bus_initialize(SPI3_HOST, &touch_bus_config, SPI_DMA_CH_AUTO),
                        TAG, "initialize touch SPI bus failed");
    const esp_lcd_panel_io_spi_config_t touch_io_config =
        ESP_LCD_TOUCH_IO_SPI_XPT2046_CONFIG(config->pin_touch_cs);
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)SPI3_HOST,
                                                   &touch_io_config, &s_touch_io),
                        TAG, "create touch panel IO failed");
    const esp_lcd_touch_config_t touch_config = make_touch_config(config);
    ESP_RETURN_ON_ERROR(esp_lcd_touch_new_spi_xpt2046(s_touch_io, &touch_config, &s_touch),
                        TAG, "create XPT2046 touch failed");
    return register_touch(config);
}
#endif

static esp_err_t init_touch_i2c(const esp_bms_lvgl_bridge_config_t *config)
{
    ESP_RETURN_ON_FALSE(config->pin_touch_sda != GPIO_NUM_NC &&
                            config->pin_touch_scl != GPIO_NUM_NC &&
                            config->touch_i2c_address > 0U &&
                            config->touch_i2c_clock_hz > 0U,
                        ESP_ERR_INVALID_ARG, TAG, "I2C touch configuration is incomplete");
    const i2c_master_bus_config_t i2c_bus_config = {
        .i2c_port = -1,
        .sda_io_num = config->pin_touch_sda,
        .scl_io_num = config->pin_touch_scl,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = config->touch_i2c_internal_pullup,
    };
    ESP_RETURN_ON_ERROR(i2c_new_master_bus(&i2c_bus_config, &s_touch_i2c_bus),
                        TAG, "initialize touch I2C bus failed");
    const esp_lcd_panel_io_i2c_config_t touch_io_config = {
        .dev_addr = config->touch_i2c_address,
        .scl_speed_hz = config->touch_i2c_clock_hz,
        .control_phase_bytes = config->touch_i2c_control_phase_bytes,
        .dc_bit_offset = config->touch_i2c_dc_bit_offset,
        .lcd_cmd_bits = config->touch_i2c_cmd_bits,
        .lcd_param_bits = config->touch_i2c_param_bits,
        .flags.disable_control_phase = config->touch_i2c_disable_control_phase,
    };
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_io_i2c(s_touch_i2c_bus, &touch_io_config, &s_touch_io),
                        TAG, "create touch I2C panel IO failed");
#if ESP_BMS_PROFILE_TOUCH_FT5X06 || ESP_BMS_PROFILE_TOUCH_GT1151 || \
    ESP_BMS_PROFILE_TOUCH_GT911 || ESP_BMS_PROFILE_TOUCH_CST816S
    const esp_lcd_touch_config_t touch_config = make_touch_config(config);
#endif
#if ESP_BMS_PROFILE_TOUCH_FT5X06
    if (config->touch_driver == ESP_BMS_LVGL_TOUCH_FT5X06) {
        ESP_RETURN_ON_ERROR(esp_lcd_touch_new_i2c_ft5x06(s_touch_io, &touch_config, &s_touch),
                            TAG, "create FT5X06 touch failed");
    } else
 #endif
 #if ESP_BMS_PROFILE_TOUCH_GT1151
    if (config->touch_driver == ESP_BMS_LVGL_TOUCH_GT1151) {
        ESP_RETURN_ON_ERROR(esp_lcd_touch_new_i2c_gt1151(s_touch_io, &touch_config, &s_touch),
                            TAG, "create GT1151 touch failed");
    } else
 #endif
 #if ESP_BMS_PROFILE_TOUCH_GT911
    if (config->touch_driver == ESP_BMS_LVGL_TOUCH_GT911) {
        ESP_RETURN_ON_ERROR(esp_lcd_touch_new_i2c_gt911(s_touch_io, &touch_config, &s_touch),
                            TAG, "create GT911 touch failed");
    } else
 #endif
 #if ESP_BMS_PROFILE_TOUCH_CST816S
    if (config->touch_driver == ESP_BMS_LVGL_TOUCH_CST816S) {
        ESP_RETURN_ON_ERROR(esp_lcd_touch_new_i2c_cst816s(s_touch_io, &touch_config, &s_touch),
                            TAG, "create CST816S touch failed");
    } else
 #endif
    {
        return ESP_ERR_NOT_SUPPORTED;
    }
    return register_touch(config);
}

static esp_err_t init_touch(const esp_bms_lvgl_bridge_config_t *config)
{
    if (config->touch_driver == ESP_BMS_LVGL_TOUCH_NONE) {
        ESP_LOGI(TAG, "touch disabled by profile");
        return ESP_OK;
    }
    ESP_RETURN_ON_FALSE(!config->touch_use_irq || config->pin_touch_irq != GPIO_NUM_NC,
                        ESP_ERR_INVALID_ARG, TAG, "touch IRQ is enabled without a GPIO");
    switch (config->touch_driver) {
 #if ESP_BMS_PROFILE_TOUCH_XPT2046
    case ESP_BMS_LVGL_TOUCH_XPT2046:
        return init_touch_xpt2046(config);
 #endif
    case ESP_BMS_LVGL_TOUCH_FT5X06:
    case ESP_BMS_LVGL_TOUCH_GT1151:
    case ESP_BMS_LVGL_TOUCH_GT911:
    case ESP_BMS_LVGL_TOUCH_CST816S:
        return init_touch_i2c(config);
    default:
        return ESP_ERR_NOT_SUPPORTED;
    }
}

#if ESP_BMS_PROFILE_PANEL_ST7796
/**
 * Replaces the adapter's I80 completion hook so this bridge learns when the DMA has
 * released its shared draw buffer. The adapter's own bookkeeping (dummy-draw event,
 * flush_ready) is preserved by forwarding through its public notify API, which runs
 * the same handler the adapter's own I80 hook used.
 */
static bool IRAM_ATTR i80_color_trans_done(esp_lcd_panel_io_handle_t panel_io,
                                           esp_lcd_panel_io_event_data_t *edata,
                                           void *user_ctx)
{
    (void)panel_io;
    (void)edata;
    (void)user_ctx;
    BaseType_t need_yield = pdFALSE;
    /* One transfer left the bus; a waiting draw callback may reuse its bounce buffer. */
    portENTER_CRITICAL_ISR(&s_i80_trans_lock);
    if (s_i80_trans_in_flight > 0U) {
        --s_i80_trans_in_flight;
    }
    portEXIT_CRITICAL_ISR(&s_i80_trans_lock);
    if (s_i80_trans_done_sem) {
        xSemaphoreGiveFromISR(s_i80_trans_done_sem, &need_yield);
    }
    const bool adapter_yield = esp_lv_adapter_display_notify_color_trans_done_from_isr(s_display);
    return adapter_yield || (need_yield == pdTRUE);
}

static esp_err_t i80_wait_for_transfers(uint32_t max_pending)
{
    if (i80_trans_pending() <= max_pending) {
        return ESP_OK;
    }

    ESP_RETURN_ON_FALSE(s_i80_trans_done_sem, ESP_ERR_INVALID_STATE, TAG,
                        "I80 completion semaphore is unavailable");
    TickType_t remaining = pdMS_TO_TICKS(I80_TRANS_DONE_WAIT_MS);
    TimeOut_t timeout;
    vTaskSetTimeOutState(&timeout);
    while (i80_trans_pending() > max_pending) {
        /* 二值信号量仅负责唤醒，缓冲区必须等对应的 DMA 完成后才能复用。 */
        if (xTaskCheckForTimeOut(&timeout, &remaining) == pdTRUE ||
            xSemaphoreTake(s_i80_trans_done_sem, remaining) != pdTRUE) {
            return i80_trans_pending() <= max_pending ? ESP_OK : ESP_ERR_TIMEOUT;
        }
    }
    return ESP_OK;
}

static esp_err_t i80_submit_bitmap(esp_lcd_panel_handle_t panel,
                                   int x_start, int y_start, int x_end, int y_end,
                                   const void *pixels)
{
    /* DMA 有可能先于提交函数返回而完成，必须在提交前登记。 */
    i80_trans_started();
    const esp_err_t ret = esp_lcd_panel_draw_bitmap(panel, x_start, y_start, x_end, y_end, pixels);
    if (ret != ESP_OK) {
        portENTER_CRITICAL(&s_i80_trans_lock);
        --s_i80_trans_in_flight;
        portEXIT_CRITICAL(&s_i80_trans_lock);
    }
    return ret;
}

/**
 * Custom draw bitmap callback for 16-bit I80 panels.
 * ESP32-S3 I80 DMA sends low-address byte on D[15:8] (big-endian wire order),
 * but LVGL renders RGB565 in native little-endian.  Swap bytes before sending.
 */
static esp_err_t i80_draw_bitmap_swap(lv_display_t *disp,
                                       esp_lcd_panel_handle_t panel,
                                       int x_start, int y_start,
                                       int x_end, int y_end,
                                       const void *color_map, void *user_ctx)
{
    (void)disp;
    (void)user_ctx;
    ESP_RETURN_ON_FALSE(color_map && x_end > x_start && y_end > y_start,
                        ESP_ERR_INVALID_ARG, TAG, "invalid I80 draw area");
    const uint32_t pixel_count = (uint32_t)(x_end - x_start) * (uint32_t)(y_end - y_start);
    const size_t transfer_bytes = pixel_count * sizeof(uint16_t);
    ESP_RETURN_ON_FALSE(s_i80_draw_buffer[0] && transfer_bytes <= s_i80_draw_buffer_bytes,
                        ESP_ERR_INVALID_SIZE, TAG, "I80 draw area exceeds DMA buffer");

    ESP_RETURN_ON_ERROR(i80_wait_for_transfers(0U), TAG, "I80 draw buffer is busy");
    memcpy(s_i80_draw_buffer[0], color_map, transfer_bytes);
    lv_draw_sw_rgb565_swap(s_i80_draw_buffer[0], pixel_count);
    return i80_submit_bitmap(panel, x_start, y_start, x_end, y_end, s_i80_draw_buffer[0]);
}

/**
 * Custom draw bitmap callback for the full-frame I80 path.
 *
 * LVGL renders the whole frame into one PSRAM draw buffer, so this callback sees
 * a single full-width area instead of 40-row bands.  The adapter has already
 * byte-swapped the RGB565 pixels once, so copying into an internal bounce buffer
 * and swapping again submits exactly the wire order the partial path uses.
 *
 * Bounce buffers are rotated: the copy for chunk N+1 runs while the DMA for
 * chunk N is still reading its buffer, so the transfer cost largely hides behind
 * the copy instead of adding to it.  The callback returns once the last chunk is
 * submitted; the LVGL draw buffer is already fully copied out at that point, so
 * the panel keeps draining while LVGL renders the next frame.
 */
static esp_err_t i80_draw_bitmap_full_frame(lv_display_t *disp,
                                            esp_lcd_panel_handle_t panel,
                                            int x_start, int y_start,
                                            int x_end, int y_end,
                                            const void *color_map, void *user_ctx)
{
    (void)disp;
    /* The cast path passes a non-null context for 2× nearest-neighbor scaling.
     * The registered LVGL callback always receives a null context. */
    const bool half_resolution = user_ctx != NULL;
    ESP_RETURN_ON_FALSE(color_map && x_end > x_start && y_end > y_start,
                        ESP_ERR_INVALID_ARG, TAG, "invalid I80 draw area");
    const size_t row_bytes = (size_t)(x_end - x_start) * sizeof(uint16_t);
    ESP_RETURN_ON_FALSE(s_i80_draw_buffer[0] && row_bytes > 0U &&
                            row_bytes <= s_i80_draw_buffer_bytes,
                        ESP_ERR_INVALID_SIZE, TAG, "I80 draw row exceeds DMA buffer");
    const int chunk_rows = (int)(s_i80_draw_buffer_bytes / row_bytes);
    const uint32_t buffer_count = s_i80_draw_buffer[1] ? I80_BOUNCE_BUFFER_COUNT : 1U;
    const uint8_t *src = color_map;
    uint32_t buffer_index = 0U;

    /* The previous frame's tail may still be on the bus, and it holds the bounce
     * buffers this call is about to rotate. Drain it before reusing them. */
    ESP_RETURN_ON_ERROR(i80_wait_for_transfers(0U), TAG, "previous I80 draw is busy");

    for (int y = y_start; y < y_end; y += chunk_rows) {
        const int rows = (y_end - y) < chunk_rows ? (y_end - y) : chunk_rows;
        const size_t chunk_bytes = row_bytes * (size_t)rows;
        void *const dst = s_i80_draw_buffer[buffer_index];

        /* DMA completes in order. With two buffers, prepare the next chunk
         * while the newest transfer is still reading the other buffer. */
        ESP_RETURN_ON_ERROR(i80_wait_for_transfers(buffer_count - 1U), TAG,
                            "I80 draw buffer is busy");

        if (half_resolution) {
            const size_t half_width = (size_t)(x_end - x_start) / 2U;
            for (int row = 0; row < rows; ++row) {
                uint8_t *row_dst = (uint8_t *)dst + (size_t)row * row_bytes;
                const size_t source_row = (size_t)(y - y_start + row) / 2U;
                if (row > 0 && ((y - y_start + row) & 1) != 0) {
                    memcpy(row_dst, row_dst - row_bytes, row_bytes);
                    continue;
                }
                const uint16_t *row_src = (const uint16_t *)src + source_row * half_width;
                uint32_t *pixels = (uint32_t *)row_dst;
                for (size_t column = 0U; column < half_width; ++column) {
                    const uint32_t pixel = __builtin_bswap16(row_src[column]);
                    pixels[column] = (pixel << 16) | pixel;
                }
            }
        } else {
            memcpy(dst, src, chunk_bytes);
            lv_draw_sw_rgb565_swap(dst, (uint32_t)rows * (uint32_t)(x_end - x_start));
            src += chunk_bytes;
        }
        ESP_RETURN_ON_ERROR(i80_submit_bitmap(panel, x_start, y, x_end, y + rows, dst), TAG,
                            "submit I80 draw chunk failed");
        buffer_index = (buffer_index + 1U) % buffer_count;
    }
    return ESP_OK;
}
#endif

static esp_err_t init_panel_spi(const esp_bms_lvgl_bridge_config_t *config, int max_transfer_sz)
{
    ESP_RETURN_ON_FALSE(config->panel_driver == ESP_BMS_LVGL_PANEL_ST7789 ||
                            config->panel_driver == ESP_BMS_LVGL_PANEL_ILI9341 ||
                            config->panel_driver == ESP_BMS_LVGL_PANEL_GC9A01,
                        ESP_ERR_NOT_SUPPORTED, TAG, "SPI panel driver is unsupported");
    const spi_bus_config_t bus_config = {
        .sclk_io_num = config->pin_sclk,
        .mosi_io_num = config->pin_mosi,
        .miso_io_num = config->pin_miso,
        .quadwp_io_num = GPIO_NUM_NC,
        .quadhd_io_num = GPIO_NUM_NC,
        .max_transfer_sz = max_transfer_sz,
    };
    ESP_RETURN_ON_ERROR(spi_bus_initialize(SPI2_HOST, &bus_config, SPI_DMA_CH_AUTO),
                        TAG, "initialize display SPI bus failed");
    const esp_lcd_panel_io_spi_config_t io_config = {
        .dc_gpio_num = config->pin_dc,
        .cs_gpio_num = config->pin_cs,
        .pclk_hz = config->pixel_clock_hz,
        .lcd_cmd_bits = 8,
        .lcd_param_bits = 8,
        .spi_mode = config->spi_mode,
        .trans_queue_depth = 10,
    };
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)SPI2_HOST,
                                                   &io_config, &s_panel_io),
                        TAG, "create display SPI panel IO failed");
    const esp_lcd_panel_dev_config_t panel_config = {
        .reset_gpio_num = config->pin_reset,
        .rgb_ele_order = config->rgb_element_order,
        .data_endian = LCD_RGB_DATA_ENDIAN_BIG,
        .bits_per_pixel = 16,
    };
 #if ESP_BMS_PROFILE_PANEL_ILI9341
    if (config->panel_driver == ESP_BMS_LVGL_PANEL_ILI9341) {
        return esp_lcd_new_panel_ili9341(s_panel_io, &panel_config, &s_panel);
    }
 #endif
 #if ESP_BMS_PROFILE_PANEL_GC9A01
    if (config->panel_driver == ESP_BMS_LVGL_PANEL_GC9A01) {
        return esp_lcd_new_panel_gc9a01(s_panel_io, &panel_config, &s_panel);
    }
 #endif
    return esp_lcd_new_panel_st7789(s_panel_io, &panel_config, &s_panel);
}

static esp_err_t init_panel_i80(const esp_bms_lvgl_bridge_config_t *config,
                                int max_transfer_sz,
                                bool full_refresh)
{
#if SOC_LCD_I80_SUPPORTED
    if (config->pin_rd != GPIO_NUM_NC) {
        const gpio_config_t rd_config = {
            .pin_bit_mask = 1ULL << config->pin_rd,
            .mode = GPIO_MODE_INPUT_OUTPUT,
            .pull_up_en = GPIO_PULLUP_ENABLE,
            .pull_down_en = GPIO_PULLDOWN_DISABLE,
            .intr_type = GPIO_INTR_DISABLE,
        };
        ESP_RETURN_ON_ERROR(gpio_config(&rd_config), TAG, "configure display RD pin failed");
        ESP_RETURN_ON_ERROR(gpio_set_level(config->pin_rd, 1), TAG, "drive display RD pin high failed");
    }
    const esp_lcd_i80_bus_config_t bus_config = {
        .dc_gpio_num = config->pin_dc,
        .wr_gpio_num = config->pin_wr,
        .clk_src = LCD_CLK_SRC_DEFAULT,
        .data_gpio_nums = {
            config->i80_data_pins[0], config->i80_data_pins[1], config->i80_data_pins[2], config->i80_data_pins[3],
            config->i80_data_pins[4], config->i80_data_pins[5], config->i80_data_pins[6], config->i80_data_pins[7],
            config->i80_data_pins[8], config->i80_data_pins[9], config->i80_data_pins[10], config->i80_data_pins[11],
            config->i80_data_pins[12], config->i80_data_pins[13], config->i80_data_pins[14], config->i80_data_pins[15],
        },
        .bus_width = config->i80_bus_width,
        .max_transfer_bytes = (size_t)max_transfer_sz,
        .dma_burst_size = 32,
    };
    esp_lcd_i80_bus_handle_t i80_bus = NULL;
    ESP_RETURN_ON_ERROR(esp_lcd_new_i80_bus(&bus_config, &i80_bus), TAG, "initialize display I80 bus failed");
    const esp_lcd_panel_io_i80_config_t io_config = {
        .cs_gpio_num = config->pin_cs,
        .pclk_hz = config->pixel_clock_hz,
        .trans_queue_depth = 1,
        .dc_levels = {
            .dc_idle_level = 0,
            .dc_cmd_level = 0,
            .dc_dummy_level = 0,
            .dc_data_level = 1,
        },
        .lcd_cmd_bits = 8,
        .lcd_param_bits = 8,
        .flags = {
            .swap_color_bytes = config->i80_swap_color_bytes,
            .pclk_active_neg = config->i80_pclk_active_neg,
            .pclk_idle_low = config->i80_pclk_idle_low,
        },
    };
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_io_i80(i80_bus, &io_config, &s_panel_io),
                        TAG, "create display I80 panel IO failed");
#if ESP_BMS_PROFILE_PANEL_ST7796 || ESP_BMS_PROFILE_PANEL_ILI9488
    const esp_lcd_panel_dev_config_t panel_config = {
        .reset_gpio_num = config->pin_reset,
        .rgb_ele_order = config->rgb_element_order,
        .data_endian = LCD_RGB_DATA_ENDIAN_BIG,
        .bits_per_pixel = 16,
    };
#endif
#if ESP_BMS_PROFILE_PANEL_ST7796
    if (config->panel_driver == ESP_BMS_LVGL_PANEL_ST7796) {
        /* Both I80 paths submit through internal DMA bounce buffers: the I80 DMA
         * cannot read a PSRAM source reliably. Partial mode fills buffer 0 once
         * per flush; the full-frame path rotates all buffers so a copy overlaps
         * the transfer in flight, and only then needs the second one. */
        const uint8_t buffer_count = full_refresh ? I80_BOUNCE_BUFFER_COUNT : 1U;
        s_i80_draw_buffer_bytes = (size_t)max_transfer_sz;
        for (uint8_t i = 0; i < buffer_count; ++i) {
            s_i80_draw_buffer[i] = esp_lcd_i80_alloc_draw_buffer(s_panel_io, s_i80_draw_buffer_bytes,
                                                                 MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);
            ESP_RETURN_ON_FALSE(s_i80_draw_buffer[i], ESP_ERR_NO_MEM, TAG,
                                "allocate I80 internal DMA draw buffer failed");
        }
        ESP_LOGI(TAG, "I80 RD pin=%d, internal DMA draw buffers=%u x %u (%s)", config->pin_rd,
                 (unsigned)buffer_count, (unsigned)s_i80_draw_buffer_bytes,
                 full_refresh ? "full-frame" : "partial");
        return esp_lcd_new_panel_st7796(s_panel_io, &panel_config, &s_panel);
    }
 #endif
 #if ESP_BMS_PROFILE_PANEL_ILI9488
    if (config->panel_driver == ESP_BMS_LVGL_PANEL_ILI9488) {
        return esp_lcd_new_panel_ili9488(s_panel_io, &panel_config, 0, &s_panel);
    }
 #endif
    return ESP_ERR_NOT_SUPPORTED;
#else
    (void)config;
    (void)max_transfer_sz;
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

static esp_err_t init_panel(const esp_bms_lvgl_bridge_config_t *config,
                            int max_transfer_sz,
                            bool full_refresh)
{
    ESP_RETURN_ON_FALSE(config->pin_cs != GPIO_NUM_NC && config->pin_dc != GPIO_NUM_NC,
                        ESP_ERR_INVALID_ARG, TAG, "display CS/DC pins are required");
    switch (config->display_bus) {
    case ESP_BMS_LVGL_DISPLAY_BUS_SPI:
        ESP_RETURN_ON_FALSE(config->pin_sclk != GPIO_NUM_NC && config->pin_mosi != GPIO_NUM_NC,
                            ESP_ERR_INVALID_ARG, TAG, "display SPI pins are incomplete");
        return init_panel_spi(config, max_transfer_sz);
    case ESP_BMS_LVGL_DISPLAY_BUS_I80:
        ESP_RETURN_ON_FALSE(config->pin_wr != GPIO_NUM_NC &&
                                (config->i80_bus_width == 8U || config->i80_bus_width == 16U),
                            ESP_ERR_INVALID_ARG, TAG, "display I80 pins are incomplete");
        return init_panel_i80(config, max_transfer_sz, full_refresh);
    default:
        return ESP_ERR_NOT_SUPPORTED;
    }
}

esp_err_t esp_bms_lvgl_bridge_init(const esp_bms_lvgl_bridge_config_t *config)
{
    ESP_RETURN_ON_FALSE(config, ESP_ERR_INVALID_ARG, TAG, "config is required");
    ESP_RETURN_ON_FALSE(!s_initialized, ESP_ERR_INVALID_STATE, TAG, "bridge already initialized");
    ESP_RETURN_ON_FALSE(config->physical_width > 0 && config->physical_height > 0 &&
                            config->pixel_clock_hz > 0U,
                        ESP_ERR_INVALID_ARG, TAG, "invalid display configuration");

    const uint16_t hres = logical_hres(config);
    const uint16_t vres = logical_vres(config);
    const uint16_t draw_buffer_height = LVGL_SPI_DRAW_BUFFER_HEIGHT;
    const size_t draw_buffer_bytes = (size_t)hres * draw_buffer_height * sizeof(uint16_t);
    const size_t full_frame_bytes = (size_t)hres * vres * sizeof(uint16_t);
    size_t psram_free = 0;
    size_t psram_largest = 0;
    /* Full-frame refresh on 16-bit I80 panels with PSRAM: every frame renders
     * into a full-screen PSRAM buffer and the panel updates in a sweep of
     * back-to-back transfers, so page drags and carousel transitions no longer
     * refresh in visible 40-row bands.
     *
     * The frame still goes through the internal DMA bounce buffers (a PSRAM
     * source garbles the panel) and those buffers rotate, so each copy overlaps
     * the transfer already in flight. With two LVGL draw buffers LVGL can also
     * start rendering the next frame while the last chunk drains.
     *
     * The adapter's DOUBLE_FULL/TRIPLE_FULL tear-avoidance modes stay unused:
     * they are RGB/MIPI-only and need panel frame buffers.
     *
     * The hardware byte swizzle flag must stay off: the draw callback performs
     * the RGB565 byte swap in software, and a second hardware swap would
     * garble the colors. */
    const bool use_full_refresh =
        LVGL_FULL_REFRESH_DOUBLE_BUFFER &&
        config->display_bus == ESP_BMS_LVGL_DISPLAY_BUS_I80 &&
        config->i80_bus_width == 16U &&
        !config->i80_swap_color_bytes &&
        psram_can_hold_lvgl_buffers(full_frame_bytes, true, &psram_free, &psram_largest);
    const uint16_t effective_buffer_height = use_full_refresh ? vres : draw_buffer_height;
    /* Full-frame mode renders the whole screen but still submits through the
     * internal DMA bounce buffer, so the transfer size is one chunk, not a frame. */
    const size_t full_frame_chunk_bytes =
        (size_t)hres * LVGL_FULL_FRAME_CHUNK_ROWS * sizeof(uint16_t);
    const int max_transfer_sz =
        (int)(use_full_refresh ? full_frame_chunk_bytes : draw_buffer_bytes);
    bool use_psram_buffers = false;
    bool use_double_buffer = false;
    if (use_full_refresh) {
        use_psram_buffers = true;
        /* Two full-screen PSRAM buffers let LVGL start the next frame while the
         * last DMA chunk is still draining. The draw callback has already copied
         * the finished frame out of its buffer by then, so nothing races. */
        use_double_buffer = LVGL_REQUIRE_DOUBLE_BUFFER &&
                            psram_can_hold_lvgl_buffers(full_frame_bytes, true, NULL, NULL);
    } else {
        use_psram_buffers = psram_can_hold_lvgl_buffers(draw_buffer_bytes,
                                                        false,
                                                        &psram_free,
                                                        &psram_largest);
#if CONFIG_SPIRAM
        /* Do not turn PSRAM pressure into two internal draw buffers. */
        use_double_buffer = LVGL_REQUIRE_DOUBLE_BUFFER &&
                            config->display_bus != ESP_BMS_LVGL_DISPLAY_BUS_I80 &&
                            psram_can_hold_lvgl_buffers(draw_buffer_bytes, true, NULL, NULL);
#else
        use_double_buffer = LVGL_REQUIRE_DOUBLE_BUFFER &&
                            config->display_bus != ESP_BMS_LVGL_DISPLAY_BUS_I80;
#endif
    }
    s_physical_width = config->physical_width;
    s_physical_height = config->physical_height;
    s_panel_mirror_x = config->panel_mirror_x;
    s_touch_driver = config->touch_driver;

    ESP_LOGI(TAG, "init display bus=%d panel=%d hres=%u vres=%u pclk=%lu dma_max=%d full_refresh=%s",
             config->display_bus, config->panel_driver, hres, vres,
             (unsigned long)config->pixel_clock_hz, max_transfer_sz,
             use_full_refresh ? "yes" : "no");
    ESP_RETURN_ON_ERROR(init_xl9555(config), TAG, "initialize board expander failed");
    ESP_RETURN_ON_ERROR(configure_backlight(config->pin_backlight, config->backlight_on_level),
                        TAG, "configure backlight failed");
    if (config->power_on_delay_ms > 0U) {
        vTaskDelay(pdMS_TO_TICKS(config->power_on_delay_ms));
    }
    ESP_RETURN_ON_ERROR(init_panel(config, max_transfer_sz, use_full_refresh), TAG, "create display panel failed");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_reset(s_panel), TAG, "reset panel failed");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_init(s_panel), TAG, "init panel failed");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_invert_color(s_panel, config->invert_color),
                        TAG, "set inversion failed");

    bool swap_xy = false;
    bool mirror_x = false;
    bool mirror_y = false;
    panel_rotation_flags(config->rotation, &swap_xy, &mirror_x, &mirror_y);
    ESP_RETURN_ON_ERROR(esp_lcd_panel_swap_xy(s_panel, swap_xy), TAG, "set panel swap_xy failed");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_mirror(s_panel, mirror_x, mirror_y), TAG, "set panel mirror failed");
    s_rotation = config->rotation;
    ESP_RETURN_ON_ERROR(esp_lcd_panel_disp_on_off(s_panel, true), TAG, "turn panel on failed");

    esp_lv_adapter_config_t adapter_config = ESP_LV_ADAPTER_DEFAULT_CONFIG();
    adapter_config.task_core_id = LVGL_TASK_CORE_ID;
    adapter_config.task_max_delay_ms = LVGL_TASK_MAX_DELAY_MS;
#if CONFIG_ESP_LVGL_ADAPTER_LVGL_THREAD_STACK_IN_PSRAM
    adapter_config.stack_in_psram = use_psram_buffers;
#endif
    ESP_RETURN_ON_ERROR(esp_lv_adapter_init(&adapter_config), TAG, "init LVGL adapter failed");
    esp_lv_adapter_display_config_t display_config =
        ESP_LV_ADAPTER_DISPLAY_SPI_WITHOUT_PSRAM_DEFAULT_CONFIG(
            s_panel, s_panel_io, hres, vres, ESP_LV_ADAPTER_ROTATE_0);
    display_config.profile.use_psram = use_psram_buffers;
    display_config.profile.buffer_height = effective_buffer_height;
    display_config.profile.require_double_buffer = use_double_buffer;
    s_display = esp_lv_adapter_register_display(&display_config);
    ESP_RETURN_ON_FALSE(s_display, ESP_FAIL, TAG, "register adapter display failed");
    esp_bms_lvgl_bridge_reset_metrics();
    lv_display_add_event_cb(s_display, bridge_metrics_event_cb, LV_EVENT_INVALIDATE_AREA, NULL);
    lv_display_add_event_cb(s_display, bridge_metrics_event_cb, LV_EVENT_RENDER_START, NULL);
    lv_display_add_event_cb(s_display, bridge_metrics_event_cb, LV_EVENT_RENDER_READY, NULL);
    lv_display_add_event_cb(s_display, bridge_metrics_event_cb, LV_EVENT_FLUSH_START, NULL);
    lv_display_add_event_cb(s_display, bridge_metrics_event_cb, LV_EVENT_FLUSH_FINISH, NULL);
    lv_display_add_event_cb(s_display, bridge_metrics_event_cb, LV_EVENT_FLUSH_WAIT_START, NULL);
    lv_display_add_event_cb(s_display, bridge_metrics_event_cb, LV_EVENT_FLUSH_WAIT_FINISH, NULL);
#if ESP_BMS_PROFILE_PANEL_ST7796
    /* Both I80 paths submit the same wire order: the adapter byte-swaps the
     * RGB565 frame once, so the bridge swaps it back while copying into the
     * internal DMA bounce buffer.
     *
     * Partial mode copies one band per flush; full-frame mode copies whole-frame
     * chunks. Both reuse that one buffer, so both need the transfer-done hook to
     * know when the DMA has released it. */
    if (config->display_bus == ESP_BMS_LVGL_DISPLAY_BUS_I80) {
        const esp_lv_adapter_draw_bitmap_callbacks_t cbs = {
            .custom_draw_bitmap = use_full_refresh ? i80_draw_bitmap_full_frame
                                                   : i80_draw_bitmap_swap,
        };
        ESP_RETURN_ON_ERROR(esp_lv_adapter_set_draw_bitmap_callbacks(s_display, &cbs, NULL),
                            TAG, "set draw bitmap callbacks failed");

        /* Take over the I80 completion hook so the draw callbacks can wait for
         * the DMA to release the shared buffer before refilling it. Registered
         * after the adapter so it replaces the adapter's hook; the hook forwards
         * to the adapter's public notify API to keep its bookkeeping intact. */
        if (!s_i80_trans_done_sem) {
            s_i80_trans_done_sem = xSemaphoreCreateBinary();
        }
        ESP_RETURN_ON_FALSE(s_i80_trans_done_sem, ESP_ERR_NO_MEM, TAG,
                            "I80 completion semaphore allocation failed");
        const esp_lcd_panel_io_callbacks_t io_cbs = {
            .on_color_trans_done = i80_color_trans_done,
        };
        ESP_RETURN_ON_ERROR(esp_lcd_panel_io_register_event_callbacks(s_panel_io, &io_cbs, NULL),
                            TAG, "register I80 completion callback failed");
    }
#endif

    ESP_RETURN_ON_ERROR(init_touch(config), TAG, "init touch failed");
    ESP_RETURN_ON_ERROR(set_backlight(config->pin_backlight, config->backlight_on_level),
                        TAG, "turn backlight on failed");

    ESP_LOGI(TAG,
             "LVGL buffers height=%u full_refresh=%s requested_double=%s active_double=%s psram=%s free=%u largest=%u",
             (unsigned)effective_buffer_height,
             use_full_refresh ? "yes" : "no",
             LVGL_REQUIRE_DOUBLE_BUFFER ? "yes" : "no",
             use_double_buffer ? "yes" : "no",
             use_psram_buffers ? "yes" : "no",
             (unsigned)psram_free,
             (unsigned)psram_largest);
    s_initialized = true;
    return ESP_OK;
}

static void remote_touch_read(lv_indev_t *indev, lv_indev_data_t *data)
{
    (void)indev;
    data->point = s_remote_touch_point;
    data->state = s_remote_touch_pressed ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
}

esp_err_t esp_bms_lvgl_bridge_start(void)
{
    ESP_RETURN_ON_FALSE(s_initialized, ESP_ERR_INVALID_STATE, TAG, "bridge is not initialized");
    ESP_RETURN_ON_ERROR(esp_lv_adapter_start(), TAG, "start LVGL adapter failed");
    ESP_RETURN_ON_ERROR(esp_lv_adapter_lock(1000), TAG, "lock LVGL adapter failed");
    if (!s_remote_touch_indev) {
        s_remote_touch_indev = lv_indev_create();
        if (!s_remote_touch_indev) {
            esp_lv_adapter_unlock();
            return ESP_ERR_NO_MEM;
        }
        lv_indev_set_type(s_remote_touch_indev, LV_INDEV_TYPE_POINTER);
        lv_indev_set_read_cb(s_remote_touch_indev, remote_touch_read);
    }
    esp_lv_adapter_unlock();
    return ESP_OK;
}

esp_err_t esp_bms_lvgl_bridge_lock(int32_t timeout_ms)
{
    return esp_lv_adapter_lock(timeout_ms);
}

void esp_bms_lvgl_bridge_unlock(void)
{
    esp_lv_adapter_unlock();
}


esp_err_t esp_bms_lvgl_bridge_inject_remote_touch(uint16_t x, uint16_t y, bool pressed)
{
    ESP_RETURN_ON_FALSE(s_initialized && s_display && s_remote_touch_indev,
                        ESP_ERR_INVALID_STATE, TAG, "remote touch is not initialized");
    ESP_RETURN_ON_ERROR(esp_bms_lvgl_bridge_lock(1000), TAG, "lock LVGL bridge failed");
    const int32_t width = lv_display_get_horizontal_resolution(s_display);
    const int32_t height = lv_display_get_vertical_resolution(s_display);
    esp_err_t result = ESP_OK;
    if ((int32_t)x >= width || (int32_t)y >= height) {
        result = ESP_ERR_INVALID_ARG;
    } else {
        s_remote_touch_point.x = x;
        s_remote_touch_point.y = y;
        s_remote_touch_pressed = pressed;
    }
    esp_bms_lvgl_bridge_unlock();
    return result;
}

esp_err_t esp_bms_lvgl_bridge_capture_screen_jpeg(uint8_t **jpeg, size_t *jpeg_bytes)
{
    ESP_RETURN_ON_FALSE(s_initialized && s_display && jpeg && jpeg_bytes,
                        ESP_ERR_INVALID_ARG, TAG, "invalid screen capture arguments");
    *jpeg = NULL;
    *jpeg_bytes = 0U;

    ESP_RETURN_ON_ERROR(esp_bms_lvgl_bridge_lock(1000), TAG, "lock LVGL bridge for capture failed");
    lv_obj_t *const screen = lv_display_get_screen_active(s_display);
    lv_draw_buf_t *const snapshot = screen ? lv_snapshot_take(screen, LV_COLOR_FORMAT_RGB888) : NULL;
    uint8_t *rgb = NULL;
    size_t rgb_size = 0U;
    int width = 0;
    int height = 0;
    if (snapshot) {
        width = (int)snapshot->header.w;
        height = (int)snapshot->header.h;
        const size_t row_bytes = (size_t)width * 3U;
        const size_t stride = snapshot->header.stride;
        if (width > 0 && height > 0 && stride >= row_bytes && snapshot->data &&
            (size_t)height <= SIZE_MAX / row_bytes) {
            rgb_size = row_bytes * (size_t)height;
            rgb = jpeg_calloc_align(rgb_size, 16);
            if (rgb) {
                for (int row = 0; row < height; ++row) {
                    memcpy(rgb + (size_t)row * row_bytes,
                           snapshot->data + (size_t)row * stride,
                           row_bytes);
                }
            }
        }
        lv_draw_buf_destroy(snapshot);
    }
    esp_bms_lvgl_bridge_unlock();

    if (!rgb) {
        return ESP_ERR_NO_MEM;
    }

    jpeg_enc_config_t config = DEFAULT_JPEG_ENC_CONFIG();
    config.width = width;
    config.height = height;
    config.src_type = JPEG_PIXEL_FORMAT_RGB888;
    config.subsampling = JPEG_SUBSAMPLE_420;
    config.quality = 58;
    config.rotate = JPEG_ROTATE_0D;
    config.task_enable = false;

    jpeg_enc_handle_t encoder = NULL;
    jpeg_error_t jpeg_result = jpeg_enc_open(&config, &encoder);
    if (jpeg_result != JPEG_ERR_OK) {
        jpeg_free_align(rgb);
        return ESP_FAIL;
    }

    const size_t encoded_capacity = rgb_size + rgb_size / 8U + 4096U;
    uint8_t *encoded = heap_caps_malloc(encoded_capacity, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!encoded) {
        encoded = heap_caps_malloc(encoded_capacity, MALLOC_CAP_8BIT);
    }
    if (!encoded) {
        jpeg_enc_close(encoder);
        jpeg_free_align(rgb);
        return ESP_ERR_NO_MEM;
    }
    int encoded_size = 0;
    jpeg_result = jpeg_enc_process(encoder, rgb, (int)rgb_size,
                                   encoded, (int)encoded_capacity, &encoded_size);
    jpeg_enc_close(encoder);
    jpeg_free_align(rgb);
    if (jpeg_result != JPEG_ERR_OK || encoded_size <= 0) {
        free(encoded);
        return ESP_FAIL;
    }

    *jpeg = encoded;
    *jpeg_bytes = (size_t)encoded_size;
    return ESP_OK;
}

static esp_err_t present_cast_strips(uint16_t width, uint16_t height)
{
    const size_t row_bytes = (size_t)width * sizeof(uint16_t);
    for (uint16_t y = 0U; y < height; y = (uint16_t)(y + CAST_PRESENT_STRIP_ROWS)) {
        const uint16_t end_y = y + CAST_PRESENT_STRIP_ROWS < height ?
                                   (uint16_t)(y + CAST_PRESENT_STRIP_ROWS) : height;
        const esp_err_t ret = esp_lv_adapter_dummy_draw_blit(s_display, 0, y, width, end_y,
                                                            s_cast_frame_buffer + y * row_bytes,
                                                            true);
        if (ret != ESP_OK) {
            return ret;
        }
    }
    return ESP_OK;
}

static uint32_t cast_elapsed_us(int64_t started_us)
{
    const int64_t elapsed_us = esp_timer_get_time() - started_us;
    if (elapsed_us <= 0) {
        return 0U;
    }
    return elapsed_us > UINT32_MAX ? UINT32_MAX : (uint32_t)elapsed_us;
}

esp_err_t esp_bms_lvgl_bridge_present_jpeg(uint32_t sequence,
                                           esp_bms_display_rotation_t rotation,
                                           const uint8_t *jpeg,
                                           size_t jpeg_bytes,
                                           esp_bms_lvgl_bridge_cast_metrics_t *metrics)
{
    ESP_RETURN_ON_FALSE(s_initialized && s_panel && s_display && s_cast_mode &&
                            s_cast_frame_buffer &&
                            esp_lv_adapter_get_dummy_draw_enabled(s_display),
                        ESP_ERR_INVALID_STATE, TAG, "cast mode is not active");
    ESP_RETURN_ON_FALSE(jpeg && jpeg_bytes > 0U && jpeg_bytes <= INT_MAX,
                        ESP_ERR_INVALID_ARG, TAG, "invalid cast JPEG");
    if (metrics) {
        memset(metrics, 0, sizeof(*metrics));
    }

    uint16_t expected_width = 0U;
    uint16_t expected_height = 0U;
    ESP_RETURN_ON_ERROR(esp_bms_lvgl_bridge_get_logical_resolution(rotation,
                                                                   &expected_width,
                                                                   &expected_height),
                        TAG, "resolve cast JPEG dimensions failed");
    const size_t expected_bytes = (size_t)expected_width * expected_height * sizeof(uint16_t);
    ESP_RETURN_ON_FALSE(expected_bytes <= s_cast_frame_buffer_bytes,
                        ESP_ERR_INVALID_SIZE, TAG, "cast JPEG output exceeds frame buffer");

    const int64_t decode_started_us = esp_timer_get_time();
    if (s_cast_decoder && (s_cast_decoder_width != expected_width ||
                           s_cast_decoder_height != expected_height)) {
        cast_close_decoder();
    }
    if (!s_cast_decoder) {
        jpeg_dec_config_t config = DEFAULT_JPEG_DEC_CONFIG();
        /* dummy_draw bypasses the adapter's OTHER/RGB565 pre-swap, so decode into
         * that same big-endian panel submission format for both SPI and I80. */
        config.output_type = JPEG_PIXEL_FORMAT_RGB565_BE;
        jpeg_dec_handle_t decoder = NULL;
        jpeg_error_t jpeg_ret = jpeg_dec_open(&config, &decoder);
        if (jpeg_ret != JPEG_ERR_OK || !decoder) {
            if (decoder) {
                (void)jpeg_dec_close(decoder);
            }
            ESP_LOGE(TAG, "cast JPEG seq=%u decoder open failed: %d", (unsigned)sequence, (int)jpeg_ret);
            return ESP_FAIL;
        }
        s_cast_decoder = decoder;
        s_cast_decoder_width = expected_width;
        s_cast_decoder_height = expected_height;
    }

    jpeg_dec_io_t io = {
        .inbuf = (uint8_t *)jpeg,
        .inbuf_len = (int)jpeg_bytes,
        .outbuf = s_cast_frame_buffer,
    };
    jpeg_dec_header_info_t header = { 0 };
    jpeg_error_t jpeg_ret = jpeg_dec_parse_header(s_cast_decoder, &io, &header);
    bool half_resolution = false;
#if ESP_BMS_PROFILE_PANEL_ST7796
    half_resolution = s_i80_draw_buffer[0] && header.width * 2U == expected_width &&
                      header.height * 2U == expected_height;
#endif
    if (jpeg_ret != JPEG_ERR_OK ||
        (!half_resolution && (header.width != expected_width || header.height != expected_height))) {
        ESP_LOGE(TAG,
                 "cast JPEG seq=%u header failed: err=%d got=%ux%u expected=%ux%u",
                 (unsigned)sequence,
                 (int)jpeg_ret,
                 (unsigned)header.width,
                 (unsigned)header.height,
                 (unsigned)expected_width,
                 (unsigned)expected_height);
        cast_close_decoder();
        return ESP_ERR_INVALID_SIZE;
    }
    jpeg_ret = jpeg_dec_process(s_cast_decoder, &io);
    if (jpeg_ret != JPEG_ERR_OK) {
        ESP_LOGE(TAG, "cast JPEG seq=%u decode failed: %d", (unsigned)sequence, (int)jpeg_ret);
        cast_close_decoder();
        return ESP_FAIL;
    }
    if (metrics) {
        metrics->decode_us = cast_elapsed_us(decode_started_us);
    }
    /* Overlay the touch feedback onto the decoded frame before it reaches the panel. */
    cast_overlay_touch(s_cast_frame_buffer, header.width, header.height, half_resolution ? 2U : 1U);

    const int64_t present_started_us = esp_timer_get_time();
    ESP_RETURN_ON_ERROR(esp_bms_lvgl_bridge_set_rotation(rotation), TAG,
                        "apply cast JPEG rotation failed");
    ESP_RETURN_ON_FALSE(lv_display_get_horizontal_resolution(s_display) == expected_width &&
                            lv_display_get_vertical_resolution(s_display) == expected_height,
                        ESP_ERR_INVALID_SIZE, TAG, "cast JPEG display dimensions changed");

    esp_err_t present_result;
#if ESP_BMS_PROFILE_PANEL_ST7796
    if (s_i80_draw_buffer[0]) {
        /* 复用 I80 的双缓冲连续提交整帧，等最后一块显示完才确认该帧。 */
        present_result = i80_draw_bitmap_full_frame(s_display, s_panel, 0, 0,
                                                     expected_width, expected_height,
                                                     s_cast_frame_buffer,
                                                     half_resolution ? &half_resolution : NULL);
        if (present_result == ESP_OK) {
            present_result = i80_wait_for_transfers(0U);
        }
    } else
#endif
    {
        present_result = present_cast_strips(expected_width, expected_height);
    }
    ESP_RETURN_ON_ERROR(present_result, TAG, "present cast JPEG failed");
    if (metrics) {
        metrics->present_us = cast_elapsed_us(present_started_us);
    }
    return ESP_OK;
}

lv_display_t *esp_bms_lvgl_bridge_get_display(void)
{
    return s_display;
}

lv_indev_t *esp_bms_lvgl_bridge_get_touch(void)
{
    return s_touch_indev;
}

void esp_bms_lvgl_bridge_reset_metrics(void)
{
    memset(&s_metrics, 0, sizeof(s_metrics));
    s_render_started_us = 0;
    s_flush_started_us = 0;
    s_flush_wait_started_us = 0;
}

void esp_bms_lvgl_bridge_get_metrics(esp_bms_lvgl_bridge_metrics_t *metrics)
{
    if (metrics) {
        *metrics = s_metrics;
    }
}

esp_err_t esp_bms_lvgl_bridge_load_touch_calibration(void)
{
    ESP_RETURN_ON_FALSE(s_initialized, ESP_ERR_INVALID_STATE, TAG, "bridge is not initialized");
    if (!touch_calibration_supported()) {
        memset(&s_touch_calibration, 0, sizeof(s_touch_calibration));
        memset(&s_touch_calibration_session, 0, sizeof(s_touch_calibration_session));
        s_touch_calibration_valid = false;
        return ESP_OK;
    }

    nvs_handle_t handle = 0;
    esp_err_t ret = nvs_open(TOUCH_CALIBRATION_NVS_NAMESPACE, NVS_READONLY, &handle);
    if (ret == ESP_ERR_NVS_NOT_FOUND) {
        s_touch_calibration_valid = false;
        return ESP_OK;
    }
    ESP_RETURN_ON_ERROR(ret, TAG, "open touch calibration NVS failed");

    touch_calibration_t calibration = { 0 };
    size_t size = sizeof(calibration);
    ret = nvs_get_blob(handle, TOUCH_CALIBRATION_NVS_KEY, &calibration, &size);
    nvs_close(handle);
    if (ret == ESP_ERR_NVS_NOT_FOUND) {
        s_touch_calibration_valid = false;
        return ESP_OK;
    }
    ESP_RETURN_ON_ERROR(ret, TAG, "load touch calibration failed");
    if (size != sizeof(calibration) || !touch_calibration_valid(&calibration)) {
        s_touch_calibration_valid = false;
        ESP_LOGW(TAG, "ignoring invalid touch calibration blob");
        return ESP_OK;
    }

    s_touch_calibration = calibration;
    s_touch_calibration_valid = true;
    ESP_LOGI(TAG, "touch calibration loaded x=%ld..%ld y=%ld..%ld",
             (long)calibration.x_min,
             (long)calibration.x_max,
             (long)calibration.y_min,
             (long)calibration.y_max);
    return ESP_OK;
}

esp_err_t esp_bms_lvgl_bridge_begin_touch_calibration(void)
{
    ESP_RETURN_ON_FALSE(touch_calibration_supported(), ESP_ERR_NOT_SUPPORTED,
                        TAG, "touch calibration is unsupported");
    ESP_RETURN_ON_FALSE(s_initialized && s_touch, ESP_ERR_INVALID_STATE, TAG, "touch is not initialized");
    ESP_RETURN_ON_FALSE(!s_touch_calibration_session.active,
                        ESP_ERR_INVALID_STATE, TAG, "touch calibration already active");

    memset(&s_touch_calibration_session, 0, sizeof(s_touch_calibration_session));
    s_touch_calibration_session.previous = s_touch_calibration;
    s_touch_calibration_session.previous_valid = s_touch_calibration_valid;
    s_touch_calibration_session.active = true;
    s_touch_calibration_valid = false;
    ESP_LOGI(TAG, "touch calibration started");
    return ESP_OK;
}

esp_err_t esp_bms_lvgl_bridge_add_touch_calibration_sample(uint8_t target_index,
                                                           uint16_t observed_x,
                                                           uint16_t observed_y,
                                                           uint16_t target_x,
                                                           uint16_t target_y,
                                                           bool *finished)
{
    ESP_RETURN_ON_FALSE(finished, ESP_ERR_INVALID_ARG, TAG, "finished output is required");
    *finished = false;
    ESP_RETURN_ON_FALSE(touch_calibration_supported(), ESP_ERR_NOT_SUPPORTED,
                        TAG, "touch calibration is unsupported");
    ESP_RETURN_ON_FALSE(s_touch_calibration_session.active,
                        ESP_ERR_INVALID_STATE, TAG, "touch calibration is not active");
    ESP_RETURN_ON_FALSE(target_index < TOUCH_CALIBRATION_POINT_COUNT,
                        ESP_ERR_INVALID_ARG, TAG, "invalid touch calibration target");

    touch_display_to_canonical(observed_x,
                               observed_y,
                               &s_touch_calibration_session.observed_x[target_index],
                               &s_touch_calibration_session.observed_y[target_index]);
    touch_display_to_canonical(target_x,
                               target_y,
                               &s_touch_calibration_session.target_x[target_index],
                               &s_touch_calibration_session.target_y[target_index]);
    s_touch_calibration_session.seen_mask |= (uint8_t)(1U << target_index);
    ESP_LOGI(TAG, "touch calibration point=%u observed=%u,%u target=%u,%u",
             (unsigned)target_index,
             (unsigned)observed_x,
             (unsigned)observed_y,
             (unsigned)target_x,
             (unsigned)target_y);

    if (s_touch_calibration_session.seen_mask !=
        (uint8_t)((1U << TOUCH_CALIBRATION_POINT_COUNT) - 1U)) {
        return ESP_OK;
    }

    touch_calibration_t calibration = {
        .version = TOUCH_CALIBRATION_VERSION,
    };
    const bool valid = touch_calibration_axis(s_touch_calibration_session.observed_x,
                                              s_touch_calibration_session.target_x,
                                              s_touch_raw_width - 1,
                                              &calibration.x_min,
                                              &calibration.x_max) &&
                       touch_calibration_axis(s_touch_calibration_session.observed_y,
                                              s_touch_calibration_session.target_y,
                                              s_touch_raw_height - 1,
                                              &calibration.y_min,
                                              &calibration.y_max) &&
                       touch_calibration_valid(&calibration);
    if (!valid) {
        touch_calibration_restore_previous();
        return ESP_ERR_INVALID_ARG;
    }

    esp_err_t ret = touch_calibration_save(&calibration);
    if (ret != ESP_OK) {
        touch_calibration_restore_previous();
        return ret;
    }

    s_touch_calibration = calibration;
    s_touch_calibration_valid = true;
    memset(&s_touch_calibration_session, 0, sizeof(s_touch_calibration_session));
    *finished = true;
    ESP_LOGI(TAG, "touch calibration saved x=%ld..%ld y=%ld..%ld",
             (long)calibration.x_min,
             (long)calibration.x_max,
             (long)calibration.y_min,
             (long)calibration.y_max);
    return ESP_OK;
}

void esp_bms_lvgl_bridge_cancel_touch_calibration(void)
{
    if (!touch_calibration_supported() || !s_touch_calibration_session.active) {
        return;
    }
    touch_calibration_restore_previous();
    ESP_LOGI(TAG, "touch calibration cancelled");
}

esp_err_t esp_bms_lvgl_bridge_reset_touch_calibration(void)
{
    if (s_touch_calibration_session.active) {
        memset(&s_touch_calibration_session, 0, sizeof(s_touch_calibration_session));
    }
    memset(&s_touch_calibration, 0, sizeof(s_touch_calibration));
    s_touch_calibration_valid = false;
    if (!touch_calibration_supported()) {
        return ESP_OK;
    }

    nvs_handle_t handle = 0;
    esp_err_t ret = nvs_open(TOUCH_CALIBRATION_NVS_NAMESPACE, NVS_READWRITE, &handle);
    if (ret == ESP_ERR_NVS_NOT_FOUND) {
        return ESP_OK;
    }
    ESP_RETURN_ON_ERROR(ret, TAG, "open touch calibration NVS failed");
    ret = nvs_erase_key(handle, TOUCH_CALIBRATION_NVS_KEY);
    if (ret == ESP_ERR_NVS_NOT_FOUND) {
        ret = ESP_OK;
    }
    if (ret == ESP_OK) {
        ret = nvs_commit(handle);
    }
    nvs_close(handle);
    return ret;
}

bool esp_bms_lvgl_bridge_touch_calibration_supported(void)
{
    return touch_calibration_supported();
}

bool esp_bms_lvgl_bridge_native_gestures_supported(void)
{
    /* Raw GT1151 points alone do not prove that the controller emits 0x814C gestures. */
    return false;
}

bool esp_bms_lvgl_bridge_take_native_gesture(esp_bms_lvgl_native_gesture_t *gesture)
{
    if (!gesture || s_pending_native_gesture == ESP_BMS_LVGL_NATIVE_GESTURE_NONE) {
        return false;
    }
    *gesture = s_pending_native_gesture;
    s_pending_native_gesture = ESP_BMS_LVGL_NATIVE_GESTURE_NONE;
    return true;
}

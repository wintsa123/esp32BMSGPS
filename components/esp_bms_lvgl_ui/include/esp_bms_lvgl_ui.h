#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_bms_bms_safety.h"
#include "esp_bms_lvgl_contract.h"
#include "esp_bms_instrument_theme.h"
#include "esp_err.h"
#include "lvgl.h"

#ifndef ESP_BMS_LVGL_UI_SIMULATOR
#define ESP_BMS_LVGL_UI_SIMULATOR 0
#endif

#ifndef ESP_BMS_FEATURE_DASHBOARD_S1000RR
#define ESP_BMS_FEATURE_DASHBOARD_S1000RR 0
#endif

#ifndef ESP_BMS_FEATURE_DASHBOARD_CONTROLLER
#define ESP_BMS_FEATURE_DASHBOARD_CONTROLLER 1
#endif

#ifndef ESP_BMS_FEATURE_DASHBOARD_FIREBLADE
#define ESP_BMS_FEATURE_DASHBOARD_FIREBLADE 0
#endif

#ifndef ESP_BMS_FEATURE_BMS
#define ESP_BMS_FEATURE_BMS 1
#endif

#ifndef ESP_BMS_FEATURE_CONTROLLER
#define ESP_BMS_FEATURE_CONTROLLER 1
#endif

#ifndef ESP_BMS_FEATURE_GPS
#define ESP_BMS_FEATURE_GPS 1
#endif

#ifndef ESP_BMS_FEATURE_NETWORK
#define ESP_BMS_FEATURE_NETWORK 1
#endif

#ifndef ESP_BMS_FEATURE_CAST
#define ESP_BMS_FEATURE_CAST 1
#endif

#ifndef ESP_BMS_FEATURE_BLE_MEDIA_HID
#define ESP_BMS_FEATURE_BLE_MEDIA_HID 0
#endif

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    ESP_BMS_LVGL_PAGE_BATTERY = 0,
    ESP_BMS_LVGL_PAGE_CONTROLLER = 1,
    ESP_BMS_LVGL_PAGE_GPS = 2,
    ESP_BMS_LVGL_PAGE_CAST = 3,
    ESP_BMS_LVGL_PAGE_MUSIC = 4,
    ESP_BMS_LVGL_PAGE_NAVIGATION = 5,
} esp_bms_lvgl_page_t;

typedef enum {
    ESP_BMS_LVGL_DATA_SOURCE_NONE = 0,
    ESP_BMS_LVGL_DATA_SOURCE_BMS,
    ESP_BMS_LVGL_DATA_SOURCE_CONTROLLER,
    ESP_BMS_LVGL_DATA_SOURCE_GPS,
    ESP_BMS_LVGL_DATA_SOURCE_SPEED_DASHBOARD,
} esp_bms_lvgl_data_source_t;

typedef enum {
    ESP_BMS_LVGL_ACTION_NONE = 0,
    ESP_BMS_LVGL_ACTION_SHOW_DASHBOARD = 1,
    ESP_BMS_LVGL_ACTION_SHOW_QUICK_MENU = 2,
    ESP_BMS_LVGL_ACTION_SHOW_SETTINGS = 3,
    ESP_BMS_LVGL_ACTION_ENABLE_WIFI_REPROVISIONING = 4,
    ESP_BMS_LVGL_ACTION_CYCLE_BRIGHTNESS = 5,
    ESP_BMS_LVGL_ACTION_ROTATE_DISPLAY = 6,
    ESP_BMS_LVGL_ACTION_TOGGLE_SPEED_UNIT = 7,
    ESP_BMS_LVGL_ACTION_TOGGLE_LANGUAGE = 8,
    ESP_BMS_LVGL_ACTION_START_BMS_BIND = 9,
    ESP_BMS_LVGL_ACTION_RESTORE_DEFAULTS = 10,
    ESP_BMS_LVGL_ACTION_SET_BRIGHTNESS = 11,
    ESP_BMS_LVGL_ACTION_SET_VOLUME = 12,
    ESP_BMS_LVGL_ACTION_SELECT_BMS_ANT = 13,
    ESP_BMS_LVGL_ACTION_SELECT_BMS_JK = 14,
    ESP_BMS_LVGL_ACTION_SELECT_BMS_JBD = 15,
    ESP_BMS_LVGL_ACTION_SELECT_BMS_DALY = 16,
    ESP_BMS_LVGL_ACTION_ENABLE_BLUETOOTH_ADVERTISING = 17,
    ESP_BMS_LVGL_ACTION_START_TOUCH_CALIBRATION = 19,
    ESP_BMS_LVGL_ACTION_ADD_TOUCH_CALIBRATION_SAMPLE = 20,
    ESP_BMS_LVGL_ACTION_CANCEL_TOUCH_CALIBRATION = 21,
    ESP_BMS_LVGL_ACTION_TOGGLE_CONTROLLER_CONNECTION = 22,
    ESP_BMS_LVGL_ACTION_TOGGLE_CONTROLLER_PAGE = 23,
    ESP_BMS_LVGL_ACTION_START_CONTROLLER_BIND = 24,
    ESP_BMS_LVGL_ACTION_ADJUST_CONTROLLER_WHEEL = 25,
    ESP_BMS_LVGL_ACTION_ADJUST_CONTROLLER_RATIO = 26,
    ESP_BMS_LVGL_ACTION_SET_CONTROLLER_TIRE = 27,
    ESP_BMS_LVGL_ACTION_SET_CONTROLLER_RATIO = 28,
    ESP_BMS_LVGL_ACTION_TOGGLE_SPEED_SOURCE = 29,
    ESP_BMS_LVGL_ACTION_SET_PRESET_RANGE = 30,
    ESP_BMS_LVGL_ACTION_SET_SPEED_DASHBOARD_STYLE = 31,
    ESP_BMS_LVGL_ACTION_SET_BOOT_ANIMATION_STYLE = 32,
    ESP_BMS_LVGL_ACTION_CANCEL_BMS_CONNECTION = 33,
    ESP_BMS_LVGL_ACTION_SET_SPEED_SOURCE = 34,
    ESP_BMS_LVGL_ACTION_SELECT_BMS_YANYANG = 35,
    ESP_BMS_LVGL_ACTION_PHONE_MEDIA_PREVIOUS = 36,
    ESP_BMS_LVGL_ACTION_PHONE_MEDIA_NEXT = 37,
    ESP_BMS_LVGL_ACTION_PHONE_MEDIA_VOLUME_DOWN = 38,
    ESP_BMS_LVGL_ACTION_PHONE_MEDIA_VOLUME_UP = 39,
    ESP_BMS_LVGL_ACTION_MEDIA_PLAY_PAUSE = 40,
    ESP_BMS_LVGL_ACTION_SELECT_CONTROLLER_TYPE = 41,
    ESP_BMS_LVGL_ACTION_SELECT_BMS_BLUEBABE = 42,
    ESP_BMS_LVGL_ACTION_SELECT_BMS_MINGTANG = 43,
    ESP_BMS_LVGL_ACTION_SELECT_BMS_EM02 = 44,
    ESP_BMS_LVGL_ACTION_TOGGLE_PHONE_BLUETOOTH = 45,
    ESP_BMS_LVGL_ACTION_SET_PHONE_VOLUME = 46,
    ESP_BMS_LVGL_ACTION_SELECT_BMS_DL = 47,
    ESP_BMS_LVGL_ACTION_SELECT_BMS_XIAOHA = 48,
    ESP_BMS_LVGL_ACTION_SELECT_BMS_TIANPOWER = 49,
} esp_bms_lvgl_action_t;

#define ESP_BMS_LVGL_ACTION_EVENT_FLAG_COMMITTED (UINT8_C(1) << 0)
#define ESP_BMS_LVGL_ACTION_EVENT_FLAG_BRIGHTNESS_PERCENT_VALID (UINT8_C(1) << 1)
#define ESP_BMS_LVGL_ACTION_EVENT_FLAG_VOLUME_PERCENT_VALID (UINT8_C(1) << 2)
#define ESP_BMS_LVGL_ACTION_EVENT_FLAG_VOLUME_FEEDBACK_VALID (UINT8_C(1) << 3)
#define ESP_BMS_LVGL_ACTION_EVENT_FLAG_BMS_MAC_VALID (UINT8_C(1) << 4)
#define ESP_BMS_LVGL_ACTION_EVENT_FLAG_CONTROLLER_MAC_VALID (UINT8_C(1) << 5)
#define ESP_BMS_LVGL_ACTION_EVENT_FLAG_NUMERIC_DELTA_VALID (UINT8_C(1) << 6)
#define ESP_BMS_LVGL_ACTION_EVENT_FLAG_CONTROLLER_SETTING_VALID (UINT8_C(1) << 7)
#define ESP_BMS_LVGL_ROTATE_SAVE_DELAY_MS 2000U
#define ESP_BMS_LVGL_PHONE_VOLUME_HID_REFERENCE_PERCENT 50U

typedef struct {
    esp_bms_lvgl_action_t action;
    uint8_t flags;
    uint8_t brightness_percent;
    uint8_t volume_percent;
    uint8_t volume_feedback_percent;
    char bms_mac[18];
    char controller_mac[18];
    int16_t numeric_delta;
    uint8_t controller_tire_rim_inch;
    uint8_t controller_tire_aspect_percent;
    uint16_t controller_tire_width_mm;
    uint16_t controller_gear_ratio_centi;
    uint16_t touch_observed_x;
    uint16_t touch_observed_y;
    uint16_t touch_target_x;
    uint16_t touch_target_y;
    uint8_t touch_target_index;
    /* SELECT_CONTROLLER_TYPE 使用：esp_bms_ctrl_type_t 取值 */
    uint8_t controller_type;
} esp_bms_lvgl_action_event_t;

static inline bool esp_bms_lvgl_action_event_flag_get(const esp_bms_lvgl_action_event_t *event,
                                                       uint8_t flag)
{
    return event && (event->flags & flag) != 0U;
}

static inline void esp_bms_lvgl_action_event_flag_set(esp_bms_lvgl_action_event_t *event,
                                                       uint8_t flag,
                                                       bool enabled)
{
    if (!event) {
        return;
    }
    if (enabled) {
        event->flags |= flag;
    } else {
        event->flags &= (uint8_t)~flag;
    }
}

typedef enum {
    ESP_BMS_SPEED_UNIT_KMH = 0,
    ESP_BMS_SPEED_UNIT_MPH = 1,
} esp_bms_speed_unit_t;

typedef enum {
    ESP_BMS_SPEED_SOURCE_GPS = 0,
    ESP_BMS_SPEED_SOURCE_CONTROLLER = 1,
} esp_bms_speed_source_t;

typedef enum {
    ESP_BMS_SPEED_DASHBOARD_STYLE_S1000RR = 0,
    ESP_BMS_SPEED_DASHBOARD_STYLE_CONTROLLER = 1,
    ESP_BMS_SPEED_DASHBOARD_STYLE_HONDA_FIREBLADE = 2,
} esp_bms_speed_dashboard_style_t;

typedef enum {
    ESP_BMS_GPS_MODULE_PROBING = 0,
    ESP_BMS_GPS_MODULE_AVAILABLE = 1,
    ESP_BMS_GPS_MODULE_UNAVAILABLE = 2,
} esp_bms_gps_module_state_t;

typedef enum {
    ESP_BMS_BOOT_ANIMATION_CHARGE = 0,
    ESP_BMS_BOOT_ANIMATION_GAUGE_SWEEP = 1,
    ESP_BMS_BOOT_ANIMATION_GAUGE_S1000RR = ESP_BMS_BOOT_ANIMATION_GAUGE_SWEEP,
    ESP_BMS_BOOT_ANIMATION_GAUGE_HONDA_FIREBLADE = 2,
} esp_bms_boot_animation_style_t;

#define ESP_BMS_BOOT_ANIMATION_DURATION_MS 3000U
#define ESP_BMS_BOOT_ANIMATION_READY_HOLD_MS 300U

static inline esp_bms_speed_source_t esp_bms_speed_source_resolve(
    esp_bms_speed_source_t preference,
    bool gps_available,
    bool controller_online)
{
    if (preference == ESP_BMS_SPEED_SOURCE_CONTROLLER) {
        if (controller_online) {
            return ESP_BMS_SPEED_SOURCE_CONTROLLER;
        }
        if (gps_available) {
            return ESP_BMS_SPEED_SOURCE_GPS;
        }
    } else {
        if (gps_available) {
            return ESP_BMS_SPEED_SOURCE_GPS;
        }
        if (controller_online) {
            return ESP_BMS_SPEED_SOURCE_CONTROLLER;
        }
    }
    return preference;
}

typedef enum {
    ESP_BMS_WIFI_SETUP_AP = 0,
    ESP_BMS_WIFI_OFFLINE = 1,
} esp_bms_wifi_state_t;

typedef enum {
    ESP_BMS_CONTROLLER_PARAM_SOURCE_UNSET = 0,
    ESP_BMS_CONTROLLER_PARAM_SOURCE_LEGACY_WHEEL,
    ESP_BMS_CONTROLLER_PARAM_SOURCE_LOCAL,
    ESP_BMS_CONTROLLER_PARAM_SOURCE_CONTROLLER,
} esp_bms_controller_param_source_t;

#define ESP_BMS_BMS_CODE_MAX_COUNT 6U
#define ESP_BMS_BMS_CODE_TEXT_LEN 8U
#define ESP_BMS_BMS_TEMP_MAX_COUNT 6U
#define ESP_BMS_BMS_SCAN_MAX_CANDIDATES 12U
#define ESP_BMS_BMS_SCAN_NAME_LEN 24U
#define ESP_BMS_CONTROLLER_TIRE_RIM_MIN 8U
#define ESP_BMS_CONTROLLER_TIRE_RIM_MAX 24U
#define ESP_BMS_CONTROLLER_TIRE_ASPECT_MIN 30U
#define ESP_BMS_CONTROLLER_TIRE_ASPECT_MAX 100U
#define ESP_BMS_CONTROLLER_TIRE_ASPECT_STEP 5U
#define ESP_BMS_CONTROLLER_TIRE_WIDTH_MIN 50U
#define ESP_BMS_CONTROLLER_TIRE_WIDTH_MAX 200U
#define ESP_BMS_CONTROLLER_TIRE_WIDTH_STEP 5U
#define ESP_BMS_CONTROLLER_RATIO_CENTI_MIN 50U
#define ESP_BMS_CONTROLLER_RATIO_CENTI_MAX 1000U
#define ESP_BMS_CONTROLLER_RATIO_CENTI_DEFAULT 100U

#define ESP_BMS_DASHBOARD_FLAG_SPEED_VALID (UINT32_C(1) << 0)
#define ESP_BMS_DASHBOARD_FLAG_GPS_FIX_VALID (UINT32_C(1) << 1)
#define ESP_BMS_DASHBOARD_FLAG_BMS_ONLINE (UINT32_C(1) << 2)
#define ESP_BMS_DASHBOARD_FLAG_PACK_VOLTAGE_VALID (UINT32_C(1) << 3)
#define ESP_BMS_DASHBOARD_FLAG_CURRENT_VALID (UINT32_C(1) << 4)
#define ESP_BMS_DASHBOARD_FLAG_SOC_VALID (UINT32_C(1) << 5)
#define ESP_BMS_DASHBOARD_FLAG_MIN_CELL_VALID (UINT32_C(1) << 6)
#define ESP_BMS_DASHBOARD_FLAG_AVERAGE_CELL_VALID (UINT32_C(1) << 7)
#define ESP_BMS_DASHBOARD_FLAG_MAX_CELL_VALID (UINT32_C(1) << 8)
#define ESP_BMS_DASHBOARD_FLAG_DELTA_CELL_VALID (UINT32_C(1) << 9)
#define ESP_BMS_DASHBOARD_FLAG_TOTAL_CAPACITY_VALID (UINT32_C(1) << 10)
#define ESP_BMS_DASHBOARD_FLAG_CAPACITY_REMAINING_VALID (UINT32_C(1) << 11)
#define ESP_BMS_DASHBOARD_FLAG_LOCAL_BATTERY_VALID (UINT32_C(1) << 12)
#define ESP_BMS_DASHBOARD_FLAG_BLUETOOTH_ENABLED (UINT32_C(1) << 13)
#define ESP_BMS_DASHBOARD_FLAG_BLUETOOTH_ADVERTISING (UINT32_C(1) << 14)
#define ESP_BMS_DASHBOARD_FLAG_BLUETOOTH_CONNECTED (UINT32_C(1) << 15)
#define ESP_BMS_DASHBOARD_FLAG_SETUP_AP_ENABLED (UINT32_C(1) << 16)
#define ESP_BMS_DASHBOARD_FLAG_BMS_TEMPERATURE_VALID_SHIFT 17U
#define ESP_BMS_DASHBOARD_FLAG_CONTROLLER_CONNECTION_ENABLED (UINT32_C(1) << 23)
#define ESP_BMS_DASHBOARD_FLAG_CONTROLLER_PAGE_ENABLED (UINT32_C(1) << 24)
#define ESP_BMS_DASHBOARD_FLAG_CONTROLLER_ONLINE (UINT32_C(1) << 25)
#define ESP_BMS_DASHBOARD_FLAG_CONTROLLER_SPEED_VALID (UINT32_C(1) << 26)
#define ESP_BMS_DASHBOARD_FLAG_CONTROLLER_RPM_VALID (UINT32_C(1) << 27)
#define ESP_BMS_DASHBOARD_FLAG_CONTROLLER_GEAR_VALID (UINT32_C(1) << 28)
#define ESP_BMS_DASHBOARD_FLAG_CONTROLLER_POWER_VALID (UINT32_C(1) << 29)
#define ESP_BMS_DASHBOARD_FLAG_CONTROLLER_TEMP_VALID (UINT32_C(1) << 30)
#define ESP_BMS_DASHBOARD_FLAG_MOTOR_TEMP_VALID (UINT32_C(1) << 31)

typedef struct {
    char mac[18];
    char name[ESP_BMS_BMS_SCAN_NAME_LEN + 1U];
    int8_t rssi;
    bool has_name;
} esp_bms_bms_scan_candidate_t;

typedef struct {
    bool valid;
    uint8_t cell_count;
    uint16_t cell_voltage_mv[32U];
    uint16_t soh_percent;
    uint8_t charge_mos_state;
    uint8_t discharge_mos_state;
    uint8_t balance_state;
    uint32_t balance_mask;
    int32_t power_w;
    uint32_t charge_time_seconds;
    uint32_t last_charge_gap_seconds;
    uint16_t remaining_charge_minutes;
    uint16_t remaining_discharge_minutes;
    bool charge_time_valid;
    bool last_charge_gap_valid;
    bool remaining_charge_valid;
    bool remaining_discharge_valid;
} esp_bms_ant_snapshot_diagnostics_t;

typedef struct {
    uint32_t flags;
    uint32_t gps_sentences_seen;
    uint32_t uptime_seconds;
    uint32_t pack_voltage_mv;
    uint32_t total_capacity_mah;
    uint32_t capacity_remaining_mah;
    uint32_t bms_capacity_estimate_mah;
    uint32_t bms_running_time_seconds;
    uint32_t bms_cycle_capacity_mah;
    esp_bms_ant_snapshot_diagnostics_t bms_ant_diagnostics;
    uint32_t local_battery_mv;
    esp_bms_speed_unit_t speed_unit;
    esp_bms_speed_source_t speed_source;
    esp_bms_speed_source_t active_speed_source;
    esp_bms_speed_dashboard_style_t speed_dashboard_style;
    esp_bms_wifi_state_t wifi;
    uint16_t speed_deci_units;
    uint16_t average_speed_deci_units;
    int32_t average_consumption_deci_wh_per_distance;
    uint16_t preset_range_km;
    uint16_t remaining_range_km;
    int16_t current_deci_amps;
    uint16_t soc_percent;
    uint16_t min_cell_voltage_mv;
    uint16_t average_cell_voltage_mv;
    uint16_t max_cell_voltage_mv;
    uint16_t delta_cell_voltage_mv;
    int16_t bms_temperature_celsius[ESP_BMS_BMS_TEMP_MAX_COUNT];
    uint8_t brightness_percent;
    uint8_t volume_percent;
    uint8_t bms_type;
    uint8_t gps_module_state;
    uint8_t gps_satellites_visible;
    uint8_t gps_satellites_used;
    uint8_t gps_max_cn0;
    uint8_t gps_average_cn0;
    uint8_t gps_constellation_mask;
    uint8_t gps_fix_dimension;
    uint16_t gps_hdop_centi;
    uint8_t boot_animation_style;
    uint8_t bms_protection_count;
    char bms_protection_codes[ESP_BMS_BMS_CODE_MAX_COUNT][ESP_BMS_BMS_CODE_TEXT_LEN];
    uint8_t bms_warning_count;
    char bms_warning_codes[ESP_BMS_BMS_CODE_MAX_COUNT][ESP_BMS_BMS_CODE_TEXT_LEN];
    uint16_t bms_safety_supported_mask;
    uint16_t bms_safety_active_mask;
    char bluetooth_name[32];
    char bms_info_text[16];
    char bms_error_text[32];
    char setup_ap_ssid[32];
    char setup_ap_password[9];
    char setup_ap_qr_payload[96];
    uint8_t bms_scan_candidate_count;
    esp_bms_bms_scan_candidate_t bms_scan_candidates[ESP_BMS_BMS_SCAN_MAX_CANDIDATES];
    char bms_bound_name[ESP_BMS_BMS_SCAN_NAME_LEN + 1U];
    uint16_t controller_speed_deci_units;
    uint16_t controller_rpm;
    int32_t controller_power_w;
    int16_t controller_temp_c;
    int16_t motor_temp_c;
    uint8_t controller_tire_rim_inch;
    uint8_t controller_tire_aspect_percent;
    uint16_t controller_tire_width_mm;
    uint16_t controller_wheel_circumference_mm;
    uint16_t controller_gear_ratio_centi;
    uint8_t controller_param_source;
    uint8_t controller_fallback_tire_rim_inch;
    uint8_t controller_fallback_tire_aspect_percent;
    uint16_t controller_fallback_tire_width_mm;
    uint16_t controller_fallback_wheel_circumference_mm;
    uint16_t controller_fallback_gear_ratio_centi;
    uint8_t controller_gear;
    uint8_t controller_type;
    uint8_t controller_scan_active;
    uint32_t controller_scan_revision;
    uint8_t controller_scan_candidate_count;
    esp_bms_bms_scan_candidate_t controller_scan_candidates[ESP_BMS_BMS_SCAN_MAX_CANDIDATES];
    char controller_bound_name[ESP_BMS_BMS_SCAN_NAME_LEN + 1U];
    uint8_t gps_local_hour;
    uint8_t gps_local_minute;
    uint16_t gps_local_year;
    uint8_t gps_local_month;
    uint8_t gps_local_day;
    uint8_t gps_local_weekday;
    bool gps_local_time_valid;
    bool gps_local_date_valid;
    bool gps_satellite_info_valid;
    bool gps_hdop_valid;
    bool bms_running_time_valid;
    bool bms_cycle_capacity_valid;
    bool average_speed_valid;
    bool average_consumption_valid;
    bool remaining_range_valid;
    bool cast_active;
    bool bluetooth_advertise_pending;
    bool bluetooth_pairing;
    bool ble_media_hid_connected;
    bool ble_media_hid_suspended;
    bool language_zh;
    char firmware_version[32];
    esp_bms_instrument_theme_t instrument_theme;
} esp_bms_dashboard_snapshot_t;

static inline bool esp_bms_dashboard_snapshot_flag_get(const esp_bms_dashboard_snapshot_t *snapshot,
                                                        uint32_t flag)
{
    return snapshot && (snapshot->flags & flag) != 0U;
}

static inline void esp_bms_dashboard_snapshot_flag_set(esp_bms_dashboard_snapshot_t *snapshot,
                                                        uint32_t flag,
                                                        bool enabled)
{
    if (!snapshot) {
        return;
    }
    if (enabled) {
        snapshot->flags |= flag;
    } else {
        snapshot->flags &= ~flag;
    }
}

static inline uint32_t esp_bms_dashboard_snapshot_temperature_flag(uint8_t index)
{
    return (uint32_t)(UINT32_C(1) << (ESP_BMS_DASHBOARD_FLAG_BMS_TEMPERATURE_VALID_SHIFT + index));
}

static inline bool esp_bms_dashboard_snapshot_temperature_valid(const esp_bms_dashboard_snapshot_t *snapshot,
                                                                uint8_t index)
{
    return index < ESP_BMS_BMS_TEMP_MAX_COUNT &&
           esp_bms_dashboard_snapshot_flag_get(snapshot,
                                               esp_bms_dashboard_snapshot_temperature_flag(index));
}

static inline void esp_bms_dashboard_snapshot_temperature_valid_set(esp_bms_dashboard_snapshot_t *snapshot,
                                                                    uint8_t index,
                                                                    bool enabled)
{
    if (index < ESP_BMS_BMS_TEMP_MAX_COUNT) {
        esp_bms_dashboard_snapshot_flag_set(snapshot,
                                            esp_bms_dashboard_snapshot_temperature_flag(index),
                                            enabled);
    }
}

esp_err_t esp_bms_lvgl_ui_init(lv_display_t *display,
                               bool touch_calibration_supported,
                               bool native_gestures_supported);
esp_err_t esp_bms_lvgl_ui_suspend(void);
esp_err_t esp_bms_lvgl_ui_update(const esp_bms_dashboard_snapshot_t *snapshot);
esp_err_t esp_bms_lvgl_ui_boot_start(const esp_bms_dashboard_snapshot_t *snapshot);
esp_err_t esp_bms_lvgl_ui_boot_update(uint8_t progress_percent, const char *status_text);
esp_err_t esp_bms_lvgl_ui_boot_finish(const esp_bms_dashboard_snapshot_t *snapshot);
esp_err_t esp_bms_lvgl_ui_ota_update(uint8_t progress_percent,
                                     const char *status_text,
                                     bool failed);
esp_err_t esp_bms_lvgl_ui_ota_finish(void);
esp_err_t esp_bms_lvgl_ui_show_dashboard(void);
esp_err_t esp_bms_lvgl_ui_touch_calibration_result(bool success);
esp_err_t esp_bms_lvgl_ui_set_page(esp_bms_lvgl_page_t page, bool animated);
/* Caller holds the LVGL bridge lock. Slot 0 = music, slot 1 = navigation. */
int esp_bms_lvgl_ui_companion_page(void);
bool esp_bms_lvgl_ui_companion_connected(void);
void esp_bms_lvgl_ui_companion_action(uint32_t *id, uint32_t *action);
/* Publish the BLE notification session from GAP. Zero invalidates it immediately. */
void esp_bms_lvgl_ui_companion_ble_session(uint32_t session);
/* Called with the LVGL lock held. */
esp_err_t esp_bms_lvgl_ui_companion_phone_volume_report(uint32_t session, uint8_t percent);
void esp_bms_lvgl_ui_companion_ble_action(uint32_t session, uint32_t *id, uint32_t *action, uint8_t *value);
bool esp_bms_lvgl_ui_companion_phone_volume_ack(uint32_t session, uint32_t id);
#define ESP_BMS_COMPANION_MUSIC_TITLE_MAX_WIDTH 4096U
esp_err_t esp_bms_lvgl_ui_companion(unsigned slot, const char *operation,
                                    uint32_t frame, uint16_t width, uint16_t height,
                                    size_t offset, const uint8_t *data, size_t length);
/* 0=start, 1=row, 2=commit, 3=playback, 4=progress. Caller holds the LVGL bridge lock.
 * Row fields: 0=title, 1=artist. Retired field 2 is discarded. Send dimensions at offset 0.
 * Start/playback/progress fields: 0=unknown, 1=paused/stopped, 2=playing.
 * Progress payload is little-endian uint32 position_ms followed by uint32 duration_ms. */
esp_err_t esp_bms_lvgl_ui_companion_music(uint8_t operation, uint8_t field, uint32_t track,
                                        uint16_t width, uint16_t height, uint32_t offset,
                                        const uint8_t *data, size_t length);
esp_err_t esp_bms_lvgl_ui_handle_native_gesture(esp_bms_lvgl_native_gesture_t gesture);
bool esp_bms_lvgl_ui_speed_dashboard_style_available(esp_bms_speed_dashboard_style_t style);
esp_bms_speed_dashboard_style_t esp_bms_lvgl_ui_default_speed_dashboard_style(void);
esp_bms_lvgl_data_source_t esp_bms_lvgl_ui_stable_data_source(void);
bool esp_bms_lvgl_ui_drag_active(void);
esp_err_t esp_bms_lvgl_ui_take_action_event(esp_bms_lvgl_action_event_t *event);
esp_err_t esp_bms_lvgl_ui_remote_action(esp_bms_lvgl_action_t action);

esp_err_t esp_bms_lvgl_ui_take_action(esp_bms_lvgl_action_t *action);

#if ESP_BMS_LVGL_UI_SIMULATOR
esp_err_t esp_bms_lvgl_ui_simulator_open_gps_settings(void);
bool esp_bms_lvgl_ui_simulator_gps_settings_visible(void);
bool esp_bms_lvgl_ui_simulator_gps_settings_smoke(void);
bool esp_bms_lvgl_ui_simulator_settings_scroll_smoke(void);
uint32_t esp_bms_lvgl_ui_simulator_object_count(void);
uint8_t esp_bms_lvgl_ui_simulator_static_cache_count(void);
bool esp_bms_lvgl_ui_simulator_instrument_matches(const esp_bms_instrument_theme_t *theme);
bool esp_bms_lvgl_ui_simulator_boot_matches(const esp_bms_instrument_theme_t *theme,
                                           uint8_t progress_percent);
bool esp_bms_lvgl_ui_simulator_snapshot_matches(const esp_bms_dashboard_snapshot_t *snapshot);
bool esp_bms_lvgl_ui_simulator_music_smoke(void);
bool esp_bms_lvgl_ui_simulator_native_gesture_smoke(void);
#endif

#ifdef __cplusplus
}
#endif

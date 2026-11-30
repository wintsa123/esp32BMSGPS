#include <SDL.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <process.h>
#else
#include <unistd.h>
#endif

#include "esp_bms_lvgl_ui.h"
#include "esp_bms_speed_dashboard.h"
#include "host_ble_client.h"
#include "lvgl.h"
#include "companion_frame.h"

typedef enum {
    HOST_COMMAND_NONE = 0,
    HOST_COMMAND_SPEED_UP,
    HOST_COMMAND_SPEED_DOWN,
    HOST_COMMAND_PAGE_BATTERY,
    HOST_COMMAND_PAGE_CONTROLLER,
    HOST_COMMAND_PAGE_GPS,
    HOST_COMMAND_PAGE_CAST,
    HOST_COMMAND_TOGGLE_GPS_FIX,
    HOST_COMMAND_TOGGLE_GPS_MODULE,
    HOST_COMMAND_TOGGLE_BMS,
    HOST_COMMAND_TOGGLE_CONTROLLER,
    HOST_COMMAND_TOGGLE_UNIT,
    HOST_COMMAND_TOGGLE_CONSUMPTION,
    HOST_COMMAND_RESTART,
    HOST_COMMAND_QUIT,
} host_command_t;

typedef struct {
    lv_display_t *display;
    esp_bms_dashboard_snapshot_t snapshot;
    uint16_t speed_kmh_deci;
    uint16_t controller_speed_kmh_deci;
    int32_t metric_consumption_deci_wh_per_km;
    esp_bms_host_ble_client_t *host_ble;
    host_command_t pending_command;
    char **argv;
    bool running;
    bool sdl_quit_seen;
} host_app_t;

static void snapshot_flag_set(esp_bms_dashboard_snapshot_t *snapshot, uint32_t flag, bool enabled)
{
    esp_bms_dashboard_snapshot_flag_set(snapshot, flag, enabled);
}

static bool snapshot_flag_get(const esp_bms_dashboard_snapshot_t *snapshot, uint32_t flag)
{
    return esp_bms_dashboard_snapshot_flag_get(snapshot, flag);
}

static uint16_t display_speed_deci(uint16_t kmh_deci, esp_bms_speed_unit_t unit)
{
    return unit == ESP_BMS_SPEED_UNIT_MPH
               ? (uint16_t)(((uint32_t)kmh_deci * 621371U) / 1000000U)
               : kmh_deci;
}

static void refresh_speed_snapshot(host_app_t *app)
{
    esp_bms_dashboard_snapshot_t *snapshot = &app->snapshot;
    const bool controller_online =
        snapshot_flag_get(snapshot, ESP_BMS_DASHBOARD_FLAG_CONTROLLER_ONLINE);
    const bool gps_available =
        snapshot->gps_module_state == (uint8_t)ESP_BMS_GPS_MODULE_AVAILABLE;
    snapshot->active_speed_source = esp_bms_speed_source_resolve(snapshot->speed_source,
                                                                 gps_available,
                                                                 controller_online);
    const bool speed_valid = snapshot->active_speed_source == ESP_BMS_SPEED_SOURCE_CONTROLLER
                                 ? controller_online &&
                                       snapshot_flag_get(
                                           snapshot,
                                           ESP_BMS_DASHBOARD_FLAG_CONTROLLER_SPEED_VALID)
                                 : gps_available &&
                                       snapshot_flag_get(snapshot,
                                                         ESP_BMS_DASHBOARD_FLAG_GPS_FIX_VALID);
    snapshot_flag_set(snapshot, ESP_BMS_DASHBOARD_FLAG_SPEED_VALID, speed_valid);
    const uint16_t active_speed_kmh_deci =
        snapshot->active_speed_source == ESP_BMS_SPEED_SOURCE_CONTROLLER
            ? app->controller_speed_kmh_deci
            : app->speed_kmh_deci;
    snapshot->speed_deci_units = speed_valid
                                     ? display_speed_deci(active_speed_kmh_deci,
                                                          snapshot->speed_unit)
                                     : 0U;
    snapshot->average_speed_deci_units = display_speed_deci(720U, snapshot->speed_unit);
    app->snapshot.controller_speed_deci_units =
        display_speed_deci(app->controller_speed_kmh_deci, app->snapshot.speed_unit);
    snapshot->average_consumption_deci_wh_per_distance = 0;
    if (snapshot->average_consumption_valid) {
        snapshot->average_consumption_deci_wh_per_distance =
            snapshot->speed_unit == ESP_BMS_SPEED_UNIT_MPH
                ? (int32_t)(((int64_t)app->metric_consumption_deci_wh_per_km *
                             INT64_C(1609344) +
                             INT64_C(500000)) /
                            INT64_C(1000000))
                : app->metric_consumption_deci_wh_per_km;
    }
    snapshot->remaining_range_valid = esp_bms_remaining_range_km(
        snapshot->preset_range_km,
        snapshot_flag_get(snapshot, ESP_BMS_DASHBOARD_FLAG_SOC_VALID),
        snapshot->soc_percent,
        snapshot->average_consumption_valid &&
            snapshot_flag_get(snapshot, ESP_BMS_DASHBOARD_FLAG_PACK_VOLTAGE_VALID) &&
            snapshot_flag_get(snapshot, ESP_BMS_DASHBOARD_FLAG_CAPACITY_REMAINING_VALID),
        snapshot->pack_voltage_mv,
        snapshot->capacity_remaining_mah,
        app->metric_consumption_deci_wh_per_km,
        &snapshot->remaining_range_km);
}

static bool s_preview_language_zh = true;

static void init_snapshot(host_app_t *app)
{
    esp_bms_dashboard_snapshot_t *snapshot = &app->snapshot;
    memset(snapshot, 0, sizeof(*snapshot));

    snapshot->language_zh = s_preview_language_zh;    snapshot->flags = ESP_BMS_DASHBOARD_FLAG_SPEED_VALID |
                      ESP_BMS_DASHBOARD_FLAG_GPS_FIX_VALID |
                      ESP_BMS_DASHBOARD_FLAG_BMS_ONLINE |
                      ESP_BMS_DASHBOARD_FLAG_PACK_VOLTAGE_VALID |
                      ESP_BMS_DASHBOARD_FLAG_CURRENT_VALID |
                      ESP_BMS_DASHBOARD_FLAG_SOC_VALID |
                      ESP_BMS_DASHBOARD_FLAG_MIN_CELL_VALID |
                      ESP_BMS_DASHBOARD_FLAG_AVERAGE_CELL_VALID |
                      ESP_BMS_DASHBOARD_FLAG_MAX_CELL_VALID |
                      ESP_BMS_DASHBOARD_FLAG_DELTA_CELL_VALID |
                      ESP_BMS_DASHBOARD_FLAG_TOTAL_CAPACITY_VALID |
                      ESP_BMS_DASHBOARD_FLAG_CAPACITY_REMAINING_VALID |
                      ESP_BMS_DASHBOARD_FLAG_LOCAL_BATTERY_VALID |
                      ESP_BMS_DASHBOARD_FLAG_BLUETOOTH_ENABLED |
                      ESP_BMS_DASHBOARD_FLAG_CONTROLLER_CONNECTION_ENABLED |
                      ESP_BMS_DASHBOARD_FLAG_CONTROLLER_ONLINE |
                      ESP_BMS_DASHBOARD_FLAG_CONTROLLER_SPEED_VALID |
                      ESP_BMS_DASHBOARD_FLAG_CONTROLLER_RPM_VALID |
                      ESP_BMS_DASHBOARD_FLAG_CONTROLLER_GEAR_VALID |
                      ESP_BMS_DASHBOARD_FLAG_CONTROLLER_POWER_VALID |
                      ESP_BMS_DASHBOARD_FLAG_CONTROLLER_TEMP_VALID |
                      ESP_BMS_DASHBOARD_FLAG_MOTOR_TEMP_VALID;
    for (uint8_t index = 0; index < ESP_BMS_BMS_TEMP_MAX_COUNT; ++index) {
        esp_bms_dashboard_snapshot_temperature_valid_set(snapshot, index, true);
        snapshot->bms_temperature_celsius[index] = (int16_t)(24 + index);
    }

    app->speed_kmh_deci = 880U;
    app->controller_speed_kmh_deci = 860U;
    app->metric_consumption_deci_wh_per_km = 238;
    snapshot->gps_sentences_seen = 1234U;
    snapshot->uptime_seconds = 3661U;
    snapshot->bms_running_time_seconds = 36591632U;
    snapshot->bms_running_time_valid = true;
    snapshot->pack_voltage_mv = 72800U;
    snapshot->total_capacity_mah = 140000U;
    snapshot->capacity_remaining_mah = 104600U;
    snapshot->local_battery_mv = 3920U;
    snapshot->speed_unit = ESP_BMS_SPEED_UNIT_KMH;
    snapshot->speed_source = ESP_BMS_SPEED_SOURCE_GPS;
    snapshot->active_speed_source = ESP_BMS_SPEED_SOURCE_GPS;
    snapshot->speed_dashboard_style = ESP_BMS_SPEED_DASHBOARD_STYLE_HONDA_FIREBLADE;
    snapshot->gps_module_state = (uint8_t)ESP_BMS_GPS_MODULE_AVAILABLE;
    snapshot->gps_satellites_visible = 12U;
    snapshot->gps_satellites_used = 7U;
    snapshot->gps_max_cn0 = 42U;
    snapshot->gps_average_cn0 = 28U;
    snapshot->gps_constellation_mask = 0x07U;
    snapshot->gps_fix_dimension = 3U;
    snapshot->gps_hdop_centi = 85U;
    snapshot->gps_satellite_info_valid = true;
    snapshot->gps_hdop_valid = true;
    snapshot->boot_animation_style = (uint8_t)ESP_BMS_BOOT_ANIMATION_CHARGE;
    snapshot->average_speed_valid = true;
    snapshot->average_consumption_valid = true;
    snapshot->preset_range_km = ESP_BMS_PRESET_RANGE_DEFAULT_KM;
    snapshot->current_deci_amps = 126;
    snapshot->soc_percent = 76U;
    snapshot->min_cell_voltage_mv = 3625U;
    snapshot->average_cell_voltage_mv = 3640U;
    snapshot->max_cell_voltage_mv = 3653U;
    snapshot->delta_cell_voltage_mv = 28U;
    snapshot->bms_safety_supported_mask = ESP_BMS_BMS_SAFETY_KNOWN_MASK;
    snapshot->bms_safety_active_mask = 0U;
    snapshot->brightness_percent = 85U;
    snapshot->volume_percent = 65U;
    snapshot->bms_type = 0U;
    snapshot->controller_rpm = 4280U;
    snapshot->controller_power_w = 3800;
    snapshot->controller_temp_c = 46;
    snapshot->motor_temp_c = 58;
    snapshot->controller_tire_rim_inch = 17U;
    snapshot->controller_tire_aspect_percent = 70U;
    snapshot->controller_tire_width_mm = 100U;
    snapshot->controller_wheel_circumference_mm = 1800U;
    snapshot->controller_gear_ratio_centi = 100U;
    snapshot->controller_fallback_wheel_circumference_mm = 1800U;
    snapshot->controller_fallback_gear_ratio_centi = 100U;
    snapshot->controller_gear = 3U;
    snapshot->gps_local_hour = 14U;
    snapshot->gps_local_minute = 32U;
    snapshot->gps_local_year = 2026U;
    snapshot->gps_local_month = 7U;
    snapshot->gps_local_day = 15U;
    snapshot->gps_local_weekday = 3U;
    snapshot->gps_local_time_valid = true;
    snapshot->gps_local_date_valid = true;
    snapshot->wifi = ESP_BMS_WIFI_OFFLINE;
    snprintf(snapshot->bluetooth_name, sizeof(snapshot->bluetooth_name), "ESP32 BMS GPS");
    snprintf(snapshot->bms_info_text, sizeof(snapshot->bms_info_text), "BMS ONLINE");
    snprintf(snapshot->setup_ap_ssid, sizeof(snapshot->setup_ap_ssid), "fuckingBms_SIM001");
    snprintf(snapshot->setup_ap_password, sizeof(snapshot->setup_ap_password), "12345678");
    snprintf(snapshot->setup_ap_qr_payload, sizeof(snapshot->setup_ap_qr_payload),
             "WIFI:T:WPA;S:%s;P:%s;;",
             snapshot->setup_ap_ssid,
             snapshot->setup_ap_password);
    refresh_speed_snapshot(app);
}

static host_command_t command_from_key(SDL_Keycode key)
{
    switch (key) {
    case SDLK_UP:
        return HOST_COMMAND_SPEED_UP;
    case SDLK_DOWN:
        return HOST_COMMAND_SPEED_DOWN;
    case SDLK_1:
        return HOST_COMMAND_PAGE_BATTERY;
    case SDLK_2:
        return HOST_COMMAND_PAGE_CONTROLLER;
    case SDLK_3:
        return HOST_COMMAND_PAGE_GPS;
    case SDLK_4:
        return HOST_COMMAND_PAGE_CAST;
    case SDLK_f:
        return HOST_COMMAND_TOGGLE_GPS_FIX;
    case SDLK_g:
        return HOST_COMMAND_TOGGLE_GPS_MODULE;
    case SDLK_b:
        return HOST_COMMAND_TOGGLE_BMS;
    case SDLK_c:
        return HOST_COMMAND_TOGGLE_CONTROLLER;
    case SDLK_u:
        return HOST_COMMAND_TOGGLE_UNIT;
    case SDLK_e:
        return HOST_COMMAND_TOGGLE_CONSUMPTION;
    case SDLK_r:
        return HOST_COMMAND_RESTART;
    case SDLK_q:
    case SDLK_ESCAPE:
        return HOST_COMMAND_QUIT;
    default:
        return HOST_COMMAND_NONE;
    }
}

static int sdl_event_watch(void *userdata, SDL_Event *event)
{
    host_app_t *app = userdata;
    if (event->type == SDL_QUIT) {
        app->running = false;
        app->sdl_quit_seen = true;
    } else if (event->type == SDL_WINDOWEVENT &&
               event->window.event == SDL_WINDOWEVENT_CLOSE) {
        app->running = false;
    } else if (event->type == SDL_KEYDOWN && event->key.repeat == 0) {
        app->pending_command = command_from_key(event->key.keysym.sym);
    }
    return 1;
}

static void rotate_display(host_app_t *app)
{
    const int32_t width = lv_display_get_horizontal_resolution(app->display);
    const int32_t height = lv_display_get_vertical_resolution(app->display);
    lv_display_set_resolution(app->display, height, width);
}

static void restart_simulator(const host_app_t *app)
{
    fflush(NULL);
    lv_deinit();
#ifdef _WIN32
    _execvp(app->argv[0], (const char *const *)app->argv);
#else
    execvp(ESP_BMS_SIMULATOR_RESTART_RUNNER, app->argv);
#endif
    perror("模拟器热重启失败");
    exit(EXIT_FAILURE);
}

static int host_set_environment(const char *name, const char *value)
{
#ifdef _WIN32
    return _putenv_s(name, value);
#else
    return setenv(name, value, 1);
#endif
}

static bool apply_command(host_app_t *app, host_command_t command)
{
    esp_bms_dashboard_snapshot_t *snapshot = &app->snapshot;
    switch (command) {
    case HOST_COMMAND_SPEED_UP: {
        uint16_t *speed = snapshot->active_speed_source == ESP_BMS_SPEED_SOURCE_CONTROLLER
                              ? &app->controller_speed_kmh_deci
                              : &app->speed_kmh_deci;
        *speed = *speed >= 1790U ? 1800U : (uint16_t)(*speed + 10U);
        refresh_speed_snapshot(app);
        return true;
    }
    case HOST_COMMAND_SPEED_DOWN: {
        uint16_t *speed = snapshot->active_speed_source == ESP_BMS_SPEED_SOURCE_CONTROLLER
                              ? &app->controller_speed_kmh_deci
                              : &app->speed_kmh_deci;
        *speed = *speed <= 10U ? 0U : (uint16_t)(*speed - 10U);
        refresh_speed_snapshot(app);
        return true;
    }
    case HOST_COMMAND_PAGE_BATTERY:
        (void)esp_bms_lvgl_ui_set_page(ESP_BMS_LVGL_PAGE_BATTERY, true);
        return false;
    case HOST_COMMAND_PAGE_CONTROLLER:
        (void)esp_bms_lvgl_ui_set_page(ESP_BMS_LVGL_PAGE_CONTROLLER, true);
        return false;
    case HOST_COMMAND_PAGE_GPS:
        (void)esp_bms_lvgl_ui_set_page(ESP_BMS_LVGL_PAGE_GPS, true);
        return false;
    case HOST_COMMAND_PAGE_CAST:
        (void)esp_bms_lvgl_ui_set_page(ESP_BMS_LVGL_PAGE_CAST, true);
        return false;
    case HOST_COMMAND_TOGGLE_GPS_FIX:
        snapshot_flag_set(snapshot,
                          ESP_BMS_DASHBOARD_FLAG_GPS_FIX_VALID,
                          !snapshot_flag_get(snapshot, ESP_BMS_DASHBOARD_FLAG_GPS_FIX_VALID));
        refresh_speed_snapshot(app);
        return true;
    case HOST_COMMAND_TOGGLE_GPS_MODULE:
        snapshot->gps_module_state =
            snapshot->gps_module_state == (uint8_t)ESP_BMS_GPS_MODULE_AVAILABLE
                ? (uint8_t)ESP_BMS_GPS_MODULE_UNAVAILABLE
                : (uint8_t)ESP_BMS_GPS_MODULE_AVAILABLE;
        if (snapshot->gps_module_state == (uint8_t)ESP_BMS_GPS_MODULE_UNAVAILABLE) {
            snapshot_flag_set(snapshot, ESP_BMS_DASHBOARD_FLAG_GPS_FIX_VALID, false);
            snapshot->gps_local_time_valid = false;
            snapshot->gps_local_date_valid = false;
        }
        refresh_speed_snapshot(app);
        return true;
    case HOST_COMMAND_TOGGLE_BMS:
        snapshot_flag_set(snapshot,
                          ESP_BMS_DASHBOARD_FLAG_BMS_ONLINE,
                          !snapshot_flag_get(snapshot, ESP_BMS_DASHBOARD_FLAG_BMS_ONLINE));
        return true;
    case HOST_COMMAND_TOGGLE_CONTROLLER:
        snapshot_flag_set(snapshot,
                          ESP_BMS_DASHBOARD_FLAG_CONTROLLER_ONLINE,
                          !snapshot_flag_get(snapshot, ESP_BMS_DASHBOARD_FLAG_CONTROLLER_ONLINE));
        refresh_speed_snapshot(app);
        return true;
    case HOST_COMMAND_TOGGLE_UNIT:
        snapshot->speed_unit = snapshot->speed_unit == ESP_BMS_SPEED_UNIT_KMH
                                   ? ESP_BMS_SPEED_UNIT_MPH
                                   : ESP_BMS_SPEED_UNIT_KMH;
        refresh_speed_snapshot(app);
        return true;
    case HOST_COMMAND_TOGGLE_CONSUMPTION:
        snapshot->average_consumption_valid = !snapshot->average_consumption_valid;
        refresh_speed_snapshot(app);
        return true;
    case HOST_COMMAND_RESTART:
        restart_simulator(app);
        return false;
    case HOST_COMMAND_QUIT:
        app->running = false;
        return false;
    case HOST_COMMAND_NONE:
    default:
        return false;
    }
}

static bool apply_action_event(host_app_t *app, const esp_bms_lvgl_action_event_t *event)
{
    esp_bms_dashboard_snapshot_t *snapshot = &app->snapshot;
    switch (event->action) {
    case ESP_BMS_LVGL_ACTION_NONE:
        return false;
    case ESP_BMS_LVGL_ACTION_ENABLE_WIFI_REPROVISIONING:
        snapshot_flag_set(snapshot,
                          ESP_BMS_DASHBOARD_FLAG_SETUP_AP_ENABLED,
                          !snapshot_flag_get(snapshot, ESP_BMS_DASHBOARD_FLAG_SETUP_AP_ENABLED));
        snapshot->wifi = snapshot_flag_get(snapshot, ESP_BMS_DASHBOARD_FLAG_SETUP_AP_ENABLED)
                             ? ESP_BMS_WIFI_SETUP_AP
                             : ESP_BMS_WIFI_OFFLINE;
        return true;
    case ESP_BMS_LVGL_ACTION_CYCLE_BRIGHTNESS:
        snapshot->brightness_percent = snapshot->brightness_percent >= 85U
                                              ? 30U
                                              : snapshot->brightness_percent >= 60U ? 85U : 60U;
        return true;
    case ESP_BMS_LVGL_ACTION_SET_BRIGHTNESS:
        if (esp_bms_lvgl_action_event_flag_get(
                event, ESP_BMS_LVGL_ACTION_EVENT_FLAG_BRIGHTNESS_PERCENT_VALID)) {
            snapshot->brightness_percent = event->brightness_percent;
            return true;
        }
        return false;
    case ESP_BMS_LVGL_ACTION_SET_VOLUME:
        if (esp_bms_lvgl_action_event_flag_get(
                event, ESP_BMS_LVGL_ACTION_EVENT_FLAG_VOLUME_PERCENT_VALID)) {
            snapshot->volume_percent = event->volume_percent;
            return true;
        }
        return false;
    case ESP_BMS_LVGL_ACTION_ROTATE_DISPLAY:
        rotate_display(app);
        return true;
    case ESP_BMS_LVGL_ACTION_TOGGLE_SPEED_UNIT:
        snapshot->speed_unit = snapshot->speed_unit == ESP_BMS_SPEED_UNIT_KMH
                                   ? ESP_BMS_SPEED_UNIT_MPH
                                   : ESP_BMS_SPEED_UNIT_KMH;
        refresh_speed_snapshot(app);
        return true;
    case ESP_BMS_LVGL_ACTION_TOGGLE_CONTROLLER_CONNECTION:
        snapshot_flag_set(
            snapshot,
            ESP_BMS_DASHBOARD_FLAG_CONTROLLER_CONNECTION_ENABLED,
            !snapshot_flag_get(snapshot, ESP_BMS_DASHBOARD_FLAG_CONTROLLER_CONNECTION_ENABLED));
        if (app->host_ble &&
            !snapshot_flag_get(snapshot, ESP_BMS_DASHBOARD_FLAG_CONTROLLER_CONNECTION_ENABLED)) {
            (void)esp_bms_host_ble_client_disconnect(
                app->host_ble, ESP_BMS_HOST_BLE_SOURCE_CONTROLLER, snapshot);
        }
        refresh_speed_snapshot(app);
        return true;
    case ESP_BMS_LVGL_ACTION_TOGGLE_CONTROLLER_PAGE:
        snapshot_flag_set(snapshot,
                          ESP_BMS_DASHBOARD_FLAG_CONTROLLER_PAGE_ENABLED,
                          !snapshot_flag_get(snapshot, ESP_BMS_DASHBOARD_FLAG_CONTROLLER_PAGE_ENABLED));
        snapshot->speed_dashboard_style =
            snapshot_flag_get(snapshot, ESP_BMS_DASHBOARD_FLAG_CONTROLLER_PAGE_ENABLED)
                ? ESP_BMS_SPEED_DASHBOARD_STYLE_CONTROLLER
                : ESP_BMS_SPEED_DASHBOARD_STYLE_S1000RR;
        return true;
    case ESP_BMS_LVGL_ACTION_SET_SPEED_DASHBOARD_STYLE:
        if (esp_bms_lvgl_action_event_flag_get(
                event, ESP_BMS_LVGL_ACTION_EVENT_FLAG_NUMERIC_DELTA_VALID) &&
            event->numeric_delta >= ESP_BMS_SPEED_DASHBOARD_STYLE_S1000RR &&
            event->numeric_delta <= ESP_BMS_SPEED_DASHBOARD_STYLE_HONDA_FIREBLADE) {
            snapshot->speed_dashboard_style =
                (esp_bms_speed_dashboard_style_t)event->numeric_delta;
            snapshot_flag_set(
                snapshot,
                ESP_BMS_DASHBOARD_FLAG_CONTROLLER_PAGE_ENABLED,
                snapshot->speed_dashboard_style == ESP_BMS_SPEED_DASHBOARD_STYLE_CONTROLLER);
            return true;
        }
        return false;
    case ESP_BMS_LVGL_ACTION_SET_BOOT_ANIMATION_STYLE:
        if (esp_bms_lvgl_action_event_flag_get(
                event, ESP_BMS_LVGL_ACTION_EVENT_FLAG_NUMERIC_DELTA_VALID) &&
            event->numeric_delta >= ESP_BMS_BOOT_ANIMATION_CHARGE &&
            (event->numeric_delta <= ESP_BMS_BOOT_ANIMATION_GAUGE_S1000RR
#if ESP_BMS_FEATURE_DASHBOARD_FIREBLADE
                || event->numeric_delta == ESP_BMS_BOOT_ANIMATION_GAUGE_HONDA_FIREBLADE
#endif
                )) {
            snapshot->boot_animation_style = (uint8_t)event->numeric_delta;
            return true;
        }
        return false;
    case ESP_BMS_LVGL_ACTION_TOGGLE_SPEED_SOURCE:
        {
            const esp_bms_speed_source_t target =
                snapshot->speed_source == ESP_BMS_SPEED_SOURCE_GPS
                    ? ESP_BMS_SPEED_SOURCE_CONTROLLER
                    : ESP_BMS_SPEED_SOURCE_GPS;
            if (target == ESP_BMS_SPEED_SOURCE_GPS &&
                snapshot->gps_module_state !=
                    (uint8_t)ESP_BMS_GPS_MODULE_AVAILABLE) {
                return false;
            }
            snapshot->speed_source = target;
        }
        refresh_speed_snapshot(app);
        return true;
    case ESP_BMS_LVGL_ACTION_SET_PRESET_RANGE:
        if (esp_bms_lvgl_action_event_flag_get(
                event, ESP_BMS_LVGL_ACTION_EVENT_FLAG_NUMERIC_DELTA_VALID) &&
            event->numeric_delta >= 0 &&
            event->numeric_delta <= (int16_t)ESP_BMS_REMAINING_RANGE_MAX_KM) {
            snapshot->preset_range_km = (uint16_t)event->numeric_delta;
            refresh_speed_snapshot(app);
            return true;
        }
        return false;
    case ESP_BMS_LVGL_ACTION_RESTORE_DEFAULTS:
        init_snapshot(app);
        return true;
    case ESP_BMS_LVGL_ACTION_TOGGLE_PHONE_BLUETOOTH:
        if (snapshot_flag_get(snapshot, ESP_BMS_DASHBOARD_FLAG_BLUETOOTH_CONNECTED) ||
            snapshot->bluetooth_pairing) {
            snapshot_flag_set(snapshot, ESP_BMS_DASHBOARD_FLAG_BLUETOOTH_CONNECTED, false);
            snapshot_flag_set(snapshot, ESP_BMS_DASHBOARD_FLAG_BLUETOOTH_ADVERTISING, false);
            snapshot->bluetooth_pairing = false;
            snapshot->bluetooth_advertise_pending = false;
            return true;
        }
        /* fall through */
    case ESP_BMS_LVGL_ACTION_ENABLE_BLUETOOTH_ADVERTISING:
        snapshot_flag_set(
            snapshot,
            ESP_BMS_DASHBOARD_FLAG_BLUETOOTH_ADVERTISING,
            !snapshot_flag_get(snapshot, ESP_BMS_DASHBOARD_FLAG_BLUETOOTH_ADVERTISING));
        return true;
    case ESP_BMS_LVGL_ACTION_ADJUST_CONTROLLER_WHEEL:
        if (esp_bms_lvgl_action_event_flag_get(
                event, ESP_BMS_LVGL_ACTION_EVENT_FLAG_NUMERIC_DELTA_VALID)) {
            int32_t value = (int32_t)snapshot->controller_fallback_wheel_circumference_mm +
                            event->numeric_delta;
            value = value < 0 ? 0 : value > 4000 ? 4000 : value;
            snapshot->controller_fallback_wheel_circumference_mm = (uint16_t)value;
            return true;
        }
        return false;
    case ESP_BMS_LVGL_ACTION_ADJUST_CONTROLLER_RATIO:
        if (esp_bms_lvgl_action_event_flag_get(
                event, ESP_BMS_LVGL_ACTION_EVENT_FLAG_NUMERIC_DELTA_VALID)) {
            int32_t value = (int32_t)snapshot->controller_fallback_gear_ratio_centi +
                            event->numeric_delta;
            value = value < 50 ? 50 : value > 1000 ? 1000 : value;
            snapshot->controller_fallback_gear_ratio_centi = (uint16_t)value;
            return true;
        }
        return false;
    case ESP_BMS_LVGL_ACTION_SELECT_BMS_ANT:
    case ESP_BMS_LVGL_ACTION_SELECT_BMS_JK:
    case ESP_BMS_LVGL_ACTION_SELECT_BMS_JBD:
    case ESP_BMS_LVGL_ACTION_SELECT_BMS_DALY:
    case ESP_BMS_LVGL_ACTION_SELECT_BMS_YANYANG:
        snapshot->bms_type = (uint8_t)(event->action - ESP_BMS_LVGL_ACTION_SELECT_BMS_ANT);
        return true;
    case ESP_BMS_LVGL_ACTION_START_BMS_BIND:
        if (!app->host_ble) {
            return false;
        }
        if (esp_bms_lvgl_action_event_flag_get(
                event, ESP_BMS_LVGL_ACTION_EVENT_FLAG_BMS_MAC_VALID)) {
            return esp_bms_host_ble_client_connect(app->host_ble,
                                                   ESP_BMS_HOST_BLE_SOURCE_BMS,
                                                   snapshot->bms_type,
                                                   event->bms_mac,
                                                   snapshot);
        }
        return esp_bms_host_ble_client_start_scan(
            app->host_ble, ESP_BMS_HOST_BLE_SOURCE_BMS, snapshot);
    case ESP_BMS_LVGL_ACTION_START_CONTROLLER_BIND:
        if (!app->host_ble) {
            return false;
        }
        if (esp_bms_lvgl_action_event_flag_get(
                event, ESP_BMS_LVGL_ACTION_EVENT_FLAG_CONTROLLER_MAC_VALID)) {
            return esp_bms_host_ble_client_connect(app->host_ble,
                                                   ESP_BMS_HOST_BLE_SOURCE_CONTROLLER,
                                                   0U,
                                                   event->controller_mac,
                                                   snapshot);
        }
        return esp_bms_host_ble_client_start_scan(
            app->host_ble, ESP_BMS_HOST_BLE_SOURCE_CONTROLLER, snapshot);
    case ESP_BMS_LVGL_ACTION_CANCEL_BMS_CONNECTION:
        if (app->host_ble) {
            return esp_bms_host_ble_client_disconnect(
                app->host_ble, ESP_BMS_HOST_BLE_SOURCE_BMS, snapshot);
        }
        snapshot_flag_set(snapshot, ESP_BMS_DASHBOARD_FLAG_BMS_ONLINE, false);
        snprintf(snapshot->bms_info_text, sizeof(snapshot->bms_info_text), "BMS OFF");
        return true;
    case ESP_BMS_LVGL_ACTION_SET_CONTROLLER_TIRE:
        snapshot->controller_tire_rim_inch = event->controller_tire_rim_inch;
        snapshot->controller_tire_aspect_percent = event->controller_tire_aspect_percent;
        snapshot->controller_tire_width_mm = event->controller_tire_width_mm;
        return true;
    case ESP_BMS_LVGL_ACTION_SET_CONTROLLER_RATIO:
        snapshot->controller_gear_ratio_centi = event->controller_gear_ratio_centi;
        return true;
    default:
        fprintf(stderr, "simulator: action %d received (no host hardware effect)\n",
                (int)event->action);
        return false;
    }
}

static bool process_ui_action(host_app_t *app)
{
    esp_bms_lvgl_action_event_t event = { 0 };
    if (esp_bms_lvgl_ui_take_action_event(&event) != ESP_OK) {
        return false;
    }
    return apply_action_event(app, &event);
}

static void print_help(const char *program)
{
    printf("用法: %s [--portrait] [--resolution WIDTHxHEIGHT] [--headless] [--screenshot FILE.bmp] "
           "[--page battery|controller|gps|cast|music] "
           "[--style s1000rr|controller|fireblade] [--boot charge|bmw|honda] "
           "[--boot-progress 0..100] [--language zh|en]\n",
           program);
    puts("鼠标: 横向拖动=切页（黑场跟手）  下拉=快捷面板");
    puts("快捷键: 上/下=速度  1/2/3/4=页面  f=GPS定位  g=GPS模块  b=BMS  c=控制器  u=单位  e=电耗  r=重新构建并重启  q=退出");
}

static bool parse_resolution(const char *text, int32_t *width, int32_t *height)
{
    char *separator = NULL;
    char *end = NULL;
    long parsed_width;
    long parsed_height;

    separator = strchr(text, 'x');
    if (!separator) {
        separator = strchr(text, 'X');
    }
    if (!separator || separator == text || separator[1] == '\0') {
        return false;
    }
    parsed_width = strtol(text, &end, 10);
    if (end != separator || parsed_width < 64L || parsed_width > 1920L) {
        return false;
    }
    parsed_height = strtol(separator + 1, &end, 10);
    if (*end != '\0' || parsed_height < 64L || parsed_height > 1920L) {
        return false;
    }
    *width = (int32_t)parsed_width;
    *height = (int32_t)parsed_height;
    return true;
}

static bool save_screenshot(lv_display_t *display, const char *path)
{
    SDL_Renderer *renderer = lv_sdl_window_get_renderer(display);
    const int32_t width = lv_display_get_horizontal_resolution(display);
    const int32_t height = lv_display_get_vertical_resolution(display);
    SDL_Surface *surface = SDL_CreateRGBSurfaceWithFormat(0,
                                                          width,
                                                          height,
                                                          32,
                                                          SDL_PIXELFORMAT_ARGB8888);
    if (!renderer || !surface ||
        SDL_RenderReadPixels(renderer,
                             NULL,
                             SDL_PIXELFORMAT_ARGB8888,
                             surface ? surface->pixels : NULL,
                             surface ? surface->pitch : 0) != 0 ||
        SDL_SaveBMP(surface, path) != 0) {
        fprintf(stderr, "保存截图失败: %s\n", SDL_GetError());
        SDL_FreeSurface(surface);
        return false;
    }
    SDL_FreeSurface(surface);
    return true;
}

static bool speed_source_matrix_passes(void)
{
    return esp_bms_speed_source_resolve(ESP_BMS_SPEED_SOURCE_GPS, true, false) ==
               ESP_BMS_SPEED_SOURCE_GPS &&
           esp_bms_speed_source_resolve(ESP_BMS_SPEED_SOURCE_GPS, false, true) ==
               ESP_BMS_SPEED_SOURCE_CONTROLLER &&
           esp_bms_speed_source_resolve(ESP_BMS_SPEED_SOURCE_GPS, false, false) ==
               ESP_BMS_SPEED_SOURCE_GPS &&
           esp_bms_speed_source_resolve(ESP_BMS_SPEED_SOURCE_CONTROLLER, true, false) ==
               ESP_BMS_SPEED_SOURCE_GPS &&
           esp_bms_speed_source_resolve(ESP_BMS_SPEED_SOURCE_CONTROLLER, false, true) ==
               ESP_BMS_SPEED_SOURCE_CONTROLLER &&
           esp_bms_speed_source_resolve(ESP_BMS_SPEED_SOURCE_CONTROLLER, false, false) ==
               ESP_BMS_SPEED_SOURCE_CONTROLLER;
}

static bool run_capability_matrix(host_app_t *app)
{
    static const struct {
        bool gps_available;
        bool controller_online;
    } cases[] = {
        { true, false },
        { false, false },
        { false, true },
        { true, true },
    };

    for (size_t index = 0U; index < sizeof(cases) / sizeof(cases[0]); ++index) {
        app->snapshot.gps_module_state =
            cases[index].gps_available ? (uint8_t)ESP_BMS_GPS_MODULE_AVAILABLE
                                       : (uint8_t)ESP_BMS_GPS_MODULE_UNAVAILABLE;
        snapshot_flag_set(&app->snapshot,
                          ESP_BMS_DASHBOARD_FLAG_GPS_FIX_VALID,
                          false);
        snapshot_flag_set(&app->snapshot,
                          ESP_BMS_DASHBOARD_FLAG_CONTROLLER_ONLINE,
                          cases[index].controller_online);
        app->snapshot.speed_source = ESP_BMS_SPEED_SOURCE_GPS;
        refresh_speed_snapshot(app);
        if (esp_bms_lvgl_ui_update(&app->snapshot) != ESP_OK ||
            esp_bms_lvgl_ui_set_page(ESP_BMS_LVGL_PAGE_GPS, false) != ESP_OK) {
            return false;
        }
        const bool speed_page_active =
            esp_bms_lvgl_ui_stable_data_source() ==
            ESP_BMS_LVGL_DATA_SOURCE_SPEED_DASHBOARD;
        const bool speed_page_expected =
            ESP_BMS_FEATURE_GPS || ESP_BMS_FEATURE_CONTROLLER;
        if (speed_page_active != speed_page_expected) {
            fprintf(stderr,
                    "capability matrix mismatch: gps=%d controller=%d expected_speed_page=%d\n",
                    cases[index].gps_available ? 1 : 0,
                    cases[index].controller_online ? 1 : 0,
                    speed_page_expected ? 1 : 0);
            return false;
        }
        if (esp_bms_lvgl_ui_set_page(ESP_BMS_LVGL_PAGE_CAST, false) != ESP_OK ||
            esp_bms_lvgl_ui_stable_data_source() != ESP_BMS_LVGL_DATA_SOURCE_NONE ||
            esp_bms_lvgl_ui_set_page(ESP_BMS_LVGL_PAGE_BATTERY, false) != ESP_OK) {
            return false;
        }
    }

    init_snapshot(app);
    return esp_bms_lvgl_ui_update(&app->snapshot) == ESP_OK;
}

static bool run_boot_style_smoke(host_app_t *app,
                                 esp_bms_boot_animation_style_t animation_style,
                                 esp_bms_speed_dashboard_style_t dashboard_style)
{
    static const uint8_t progress_steps[] = { 0U, 25U, 32U, 40U, 55U, 70U, 85U, 100U };
    app->snapshot.boot_animation_style = (uint8_t)animation_style;
    app->snapshot.speed_dashboard_style = dashboard_style;
    snapshot_flag_set(&app->snapshot,
                      ESP_BMS_DASHBOARD_FLAG_CONTROLLER_PAGE_ENABLED,
                      dashboard_style == ESP_BMS_SPEED_DASHBOARD_STYLE_CONTROLLER);
    if (esp_bms_lvgl_ui_boot_start(&app->snapshot) != ESP_OK) {
        return false;
    }
    for (size_t index = 0U;
         index < sizeof(progress_steps) / sizeof(progress_steps[0]);
         ++index) {
        const char *status = progress_steps[index] == 100U ? "SYSTEM READY" : "GPS CHECK";
        if (esp_bms_lvgl_ui_boot_update(progress_steps[index], status) != ESP_OK ||
            (animation_style != ESP_BMS_BOOT_ANIMATION_CHARGE &&
             !esp_bms_lvgl_ui_simulator_boot_gauge_matches(animation_style,
                                                            progress_steps[index]))) {
            return false;
        }
        lv_timer_handler();
        lv_delay_ms(2);
    }
    return esp_bms_lvgl_ui_boot_finish(&app->snapshot) == ESP_OK;
}

static bool run_settings_boot_preview_smoke(
    host_app_t *app,
    esp_bms_boot_animation_style_t animation_style,
    bool test_rebuild)
{
    app->snapshot.boot_animation_style = (uint8_t)animation_style;
    const esp_bms_dashboard_snapshot_t snapshot_before = app->snapshot;
    if (esp_bms_lvgl_ui_update(&app->snapshot) != ESP_OK ||
        esp_bms_lvgl_ui_simulator_open_boot_animation_settings() != ESP_OK ||
        !esp_bms_lvgl_ui_simulator_boot_animation_settings_visible() ||
        esp_bms_lvgl_ui_simulator_play_boot_animation() != ESP_OK ||
        !esp_bms_lvgl_ui_simulator_boot_animation_preview_active()) {
        fputs("settings boot preview did not start\n", stderr);
        return false;
    }
    const uint32_t started_ms = lv_tick_get();
    while (esp_bms_lvgl_ui_simulator_boot_animation_preview_active() &&
           lv_tick_elaps(started_ms) < 4500U) {
        lv_timer_handler();
        lv_delay_ms(5);
    }
    esp_bms_lvgl_action_event_t event = { 0 };
    const bool preview_finished =
        !esp_bms_lvgl_ui_simulator_boot_animation_preview_active();
    const bool settings_restored =
        esp_bms_lvgl_ui_simulator_boot_animation_settings_visible();
    const bool no_action =
        esp_bms_lvgl_ui_take_action_event(&event) == ESP_OK &&
        event.action == ESP_BMS_LVGL_ACTION_NONE;
    const bool snapshot_unchanged =
        memcmp(&snapshot_before, &app->snapshot, sizeof(snapshot_before)) == 0;
    if (!preview_finished || !settings_restored || !no_action ||
        !snapshot_unchanged) {
        fprintf(stderr,
                "settings boot preview mismatch: finished=%d settings=%d action=%d snapshot=%d\n",
                preview_finished ? 1 : 0,
                settings_restored ? 1 : 0,
                no_action ? 1 : 0,
                snapshot_unchanged ? 1 : 0);
        return false;
    }
    if (!test_rebuild) {
        return esp_bms_lvgl_ui_show_dashboard() == ESP_OK;
    }
    if (esp_bms_lvgl_ui_simulator_play_boot_animation() != ESP_OK) {
        fputs("settings boot preview rebuild smoke did not start\n", stderr);
        return false;
    }
    rotate_display(app);
    if (esp_bms_lvgl_ui_update(&app->snapshot) != ESP_OK ||
        esp_bms_lvgl_ui_simulator_boot_animation_preview_active() ||
        !esp_bms_lvgl_ui_simulator_boot_animation_settings_visible()) {
        fputs("settings boot preview did not recover after rebuild\n", stderr);
        return false;
    }
    memset(&event, 0, sizeof(event));
    if (esp_bms_lvgl_ui_take_action_event(&event) != ESP_OK ||
        event.action != ESP_BMS_LVGL_ACTION_NONE ||
        memcmp(&snapshot_before, &app->snapshot, sizeof(snapshot_before)) != 0 ||
        esp_bms_lvgl_ui_show_dashboard() != ESP_OK) {
        fputs("settings boot preview rebuild changed state\n", stderr);
        return false;
    }
    rotate_display(app);
    return esp_bms_lvgl_ui_update(&app->snapshot) == ESP_OK;
}

#if ESP_BMS_FEATURE_DASHBOARD_FIREBLADE && \
    (ESP_BMS_FEATURE_GPS || ESP_BMS_FEATURE_CONTROLLER)
static bool run_native_dashboard_transition(host_app_t *app,
                                            esp_bms_lvgl_page_t page,
                                            uint32_t *snapshot_updates)
{
    if (esp_bms_lvgl_ui_set_page(page, true) != ESP_OK) {
        return false;
    }

    bool saw_scroll = esp_bms_lvgl_ui_drag_active();
    for (uint32_t frame = 0U; frame < 180U; ++frame) {
        app->speed_kmh_deci = (uint16_t)((*snapshot_updates * 37U) % 1801U);
        app->snapshot.controller_gear = (uint8_t)((*snapshot_updates % 6U) + 1U);
        app->snapshot.gps_local_minute = (uint8_t)(*snapshot_updates % 60U);
        refresh_speed_snapshot(app);
        if (esp_bms_lvgl_ui_update(&app->snapshot) != ESP_OK) {
            return false;
        }
        ++*snapshot_updates;
        lv_timer_handler();
        saw_scroll = saw_scroll || esp_bms_lvgl_ui_drag_active();
        if (!esp_bms_lvgl_ui_drag_active()) {
            return saw_scroll && esp_bms_lvgl_ui_simulator_snapshot_matches(&app->snapshot);
        }
        lv_delay_ms(4);
    }
    return false;
}

static bool run_native_dashboard_stress(host_app_t *app)
{
    if (lv_display_get_horizontal_resolution(app->display) != 480 ||
        lv_display_get_vertical_resolution(app->display) != 320) {
        return true;
    }

    app->snapshot.speed_dashboard_style = ESP_BMS_SPEED_DASHBOARD_STYLE_HONDA_FIREBLADE;
    refresh_speed_snapshot(app);
    if (esp_bms_lvgl_ui_update(&app->snapshot) != ESP_OK ||
        esp_bms_lvgl_ui_set_page(ESP_BMS_LVGL_PAGE_BATTERY, false) != ESP_OK ||
        esp_bms_lvgl_ui_simulator_static_cache_count() != 1U) {
        fprintf(stderr,
                "native stress setup failed: cache=%u\n",
                (unsigned)esp_bms_lvgl_ui_simulator_static_cache_count());
        return false;
    }

    const uint32_t battery_objects = esp_bms_lvgl_ui_simulator_object_count();
    uint32_t gps_objects = 0U;
    uint32_t snapshot_updates = 0U;
    for (uint32_t cycle = 0U; cycle < 6U; ++cycle) {
        const esp_bms_lvgl_page_t page = (cycle & 1U) == 0U
                                             ? ESP_BMS_LVGL_PAGE_GPS
                                             : ESP_BMS_LVGL_PAGE_BATTERY;
        if (!run_native_dashboard_transition(app, page, &snapshot_updates)) {
            fprintf(stderr,
                    "native stress transition failed: cycle=%u\n",
                    (unsigned)cycle);
            return false;
        }
        const uint32_t objects = esp_bms_lvgl_ui_simulator_object_count();
        const uint8_t expected_cache = page == ESP_BMS_LVGL_PAGE_GPS ? 2U : 1U;
        if (page == ESP_BMS_LVGL_PAGE_GPS && gps_objects == 0U) {
            gps_objects = objects;
        }
        const uint32_t expected_objects = page == ESP_BMS_LVGL_PAGE_GPS
                                              ? gps_objects
                                              : battery_objects;
        if (objects != expected_objects ||
            esp_bms_lvgl_ui_simulator_static_cache_count() != expected_cache) {
            fprintf(stderr,
                    "native stress lifecycle failed: cycle=%u objects=%u expected=%u cache=%u expected_cache=%u\n",
                    (unsigned)cycle,
                    (unsigned)objects,
                    (unsigned)expected_objects,
                    (unsigned)esp_bms_lvgl_ui_simulator_static_cache_count(),
                    (unsigned)expected_cache);
            return false;
        }
    }

    rotate_display(app);
    if (esp_bms_lvgl_ui_update(&app->snapshot) != ESP_OK ||
        esp_bms_lvgl_ui_simulator_static_cache_count() != 0U) {
        fprintf(stderr,
                "native stress portrait reset failed: cache=%u\n",
                (unsigned)esp_bms_lvgl_ui_simulator_static_cache_count());
        return false;
    }
    rotate_display(app);
    const bool passed = esp_bms_lvgl_ui_update(&app->snapshot) == ESP_OK &&
                        esp_bms_lvgl_ui_simulator_static_cache_count() == 1U &&
                        esp_bms_lvgl_ui_simulator_object_count() == battery_objects &&
                        esp_bms_lvgl_ui_simulator_snapshot_matches(&app->snapshot) &&
                        snapshot_updates >= 300U;
    if (passed) {
        printf("native carousel stress passed: %u deferred snapshots\n", snapshot_updates);
    } else {
        fprintf(stderr,
                "native stress restore failed: cache=%u objects=%u expected=%u snapshot=%d updates=%u\n",
                (unsigned)esp_bms_lvgl_ui_simulator_static_cache_count(),
                (unsigned)esp_bms_lvgl_ui_simulator_object_count(),
                (unsigned)battery_objects,
                esp_bms_lvgl_ui_simulator_snapshot_matches(&app->snapshot) ? 1 : 0,
                (unsigned)snapshot_updates);
    }
    return passed;
}
#endif

static bool run_headless_feature_matrix(host_app_t *app)
{
    const bool speed_source_ok = speed_source_matrix_passes();
    const bool capability_ok = run_capability_matrix(app);
    if (!esp_bms_lvgl_ui_simulator_music_smoke()) {
        fputs("companion music smoke failed\n", stderr);
        return false;
    }
    const bool native_gesture_ok = esp_bms_lvgl_ui_simulator_native_gesture_smoke();
    const bool settings_scroll_ok = esp_bms_lvgl_ui_simulator_settings_scroll_smoke();
    if (!speed_source_ok || !capability_ok || !native_gesture_ok || !settings_scroll_ok) {
        fprintf(stderr,
                "feature matrix failed: source=%d capability=%d gesture=%d scroll=%d\n",
                speed_source_ok ? 1 : 0,
                capability_ok ? 1 : 0,
                native_gesture_ok ? 1 : 0,
                settings_scroll_ok ? 1 : 0);
        return false;
    }
#if ESP_BMS_FEATURE_GPS
    if (!esp_bms_lvgl_ui_simulator_gps_settings_smoke() ||
        !esp_bms_lvgl_ui_simulator_gps_settings_visible()) {
        fputs("GPS settings navigation smoke failed\n", stderr);
        return false;
    }
    app->snapshot.gps_module_state = (uint8_t)ESP_BMS_GPS_MODULE_UNAVAILABLE;
    app->snapshot.gps_local_minute = (uint8_t)((app->snapshot.gps_local_minute + 1U) % 60U);
    snapshot_flag_set(&app->snapshot, ESP_BMS_DASHBOARD_FLAG_GPS_FIX_VALID, false);
    refresh_speed_snapshot(app);
    if (esp_bms_lvgl_ui_update(&app->snapshot) != ESP_OK ||
        !esp_bms_lvgl_ui_simulator_gps_settings_visible()) {
        fputs("GPS settings refresh smoke failed\n", stderr);
        return false;
    }
#else
    if (esp_bms_lvgl_ui_simulator_open_gps_settings() != ESP_ERR_INVALID_STATE ||
        esp_bms_lvgl_ui_simulator_gps_settings_visible()) {
        fputs("GPS settings should be unavailable\n", stderr);
        return false;
    }
#endif
    init_snapshot(app);
    if (esp_bms_lvgl_ui_update(&app->snapshot) != ESP_OK) {
        fputs("snapshot restore smoke failed\n", stderr);
        return false;
    }
    if (!run_boot_style_smoke(app,
                              ESP_BMS_BOOT_ANIMATION_CHARGE,
                              ESP_BMS_SPEED_DASHBOARD_STYLE_S1000RR) ||
        !run_boot_style_smoke(app,
                              ESP_BMS_BOOT_ANIMATION_GAUGE_S1000RR,
                              ESP_BMS_SPEED_DASHBOARD_STYLE_HONDA_FIREBLADE)) {
        fputs("S1000RR boot animation smoke failed\n", stderr);
        return false;
    }
#if ESP_BMS_FEATURE_DASHBOARD_FIREBLADE
    if (!run_boot_style_smoke(app,
                              ESP_BMS_BOOT_ANIMATION_GAUGE_HONDA_FIREBLADE,
                              ESP_BMS_SPEED_DASHBOARD_STYLE_S1000RR)) {
        fputs("Fireblade boot animation smoke failed\n", stderr);
        return false;
    }
#endif
    bool settings_preview_ok =
        run_settings_boot_preview_smoke(app, ESP_BMS_BOOT_ANIMATION_CHARGE, false) &&
        run_settings_boot_preview_smoke(app,
                                        ESP_BMS_BOOT_ANIMATION_GAUGE_S1000RR,
#if ESP_BMS_FEATURE_DASHBOARD_FIREBLADE
                                        false);
#else
                                        true);
#endif
#if ESP_BMS_FEATURE_DASHBOARD_FIREBLADE
    settings_preview_ok = settings_preview_ok &&
                          run_settings_boot_preview_smoke(
                              app,
                              ESP_BMS_BOOT_ANIMATION_GAUGE_HONDA_FIREBLADE,
                              true);
#endif
    if (!settings_preview_ok) {
        fputs("settings boot animation smoke failed\n", stderr);
        return false;
    }
    init_snapshot(app);
    if (esp_bms_lvgl_ui_update(&app->snapshot) != ESP_OK) {
        return false;
    }
    if (!esp_bms_lvgl_ui_simulator_snapshot_matches(&app->snapshot)) {
        fputs("BMS dashboard snapshot smoke failed\n", stderr);
        return false;
    }
#if ESP_BMS_FEATURE_DASHBOARD_FIREBLADE && \
    (ESP_BMS_FEATURE_GPS || ESP_BMS_FEATURE_CONTROLLER)
    return run_native_dashboard_stress(app);
#else
    return true;
#endif
}

int main(int argc, char **argv)
{
    bool headless = false;
    int32_t display_width = 480;
    int32_t display_height = 320;
    bool run_ok = true;
    int preview_boot_style = -1;
    uint8_t preview_boot_progress = 50U;
    esp_bms_lvgl_page_t preview_page = ESP_BMS_LVGL_PAGE_BATTERY;
    esp_bms_speed_dashboard_style_t preview_dashboard_style =
        ESP_BMS_SPEED_DASHBOARD_STYLE_HONDA_FIREBLADE;
    const char *screenshot_path = NULL;
    bool preview_language_zh = true;
    for (int index = 1; index < argc; ++index) {
        if (strcmp(argv[index], "--portrait") == 0) {
            display_width = 240;
            display_height = 320;
        } else if (strcmp(argv[index], "--resolution") == 0 && index + 1 < argc) {
            if (!parse_resolution(argv[++index], &display_width, &display_height)) {
                fputs("--resolution 必须为 64..1920 范围内的 WIDTHxHEIGHT\n", stderr);
                return 2;
            }
        } else if (strcmp(argv[index], "--headless") == 0) {
            headless = true;
        } else if (strcmp(argv[index], "--screenshot") == 0 && index + 1 < argc) {
            screenshot_path = argv[++index];
        } else if (strcmp(argv[index], "--page") == 0 && index + 1 < argc) {
            const char *page = argv[++index];
            if (strcmp(page, "battery") == 0) {
                preview_page = ESP_BMS_LVGL_PAGE_BATTERY;
            } else if (strcmp(page, "controller") == 0) {
                preview_page = ESP_BMS_LVGL_PAGE_CONTROLLER;
            } else if (strcmp(page, "gps") == 0) {
                preview_page = ESP_BMS_LVGL_PAGE_GPS;
            } else if (strcmp(page, "cast") == 0) {
                preview_page = ESP_BMS_LVGL_PAGE_CAST;
            } else if (strcmp(page, "music") == 0) {
                preview_page = ESP_BMS_LVGL_PAGE_MUSIC;
            } else {
                fprintf(stderr, "未知页面: %s\n", page);
                return 2;
            }
        } else if (strcmp(argv[index], "--style") == 0 && index + 1 < argc) {
            const char *style = argv[++index];
            if (strcmp(style, "s1000rr") == 0) {
                preview_dashboard_style = ESP_BMS_SPEED_DASHBOARD_STYLE_S1000RR;
            } else if (strcmp(style, "controller") == 0) {
                preview_dashboard_style = ESP_BMS_SPEED_DASHBOARD_STYLE_CONTROLLER;
            } else if (strcmp(style, "fireblade") == 0) {
                preview_dashboard_style = ESP_BMS_SPEED_DASHBOARD_STYLE_HONDA_FIREBLADE;
            } else {
                fprintf(stderr, "未知仪表风格: %s\n", style);
                return 2;
            }
        } else if (strcmp(argv[index], "--boot") == 0 && index + 1 < argc) {
            const char *style = argv[++index];
            if (strcmp(style, "charge") == 0) {
                preview_boot_style = ESP_BMS_BOOT_ANIMATION_CHARGE;
            } else if (strcmp(style, "gauge") == 0 || strcmp(style, "bmw") == 0) {
                preview_boot_style = ESP_BMS_BOOT_ANIMATION_GAUGE_S1000RR;
            } else if (strcmp(style, "honda") == 0) {
                preview_boot_style = ESP_BMS_BOOT_ANIMATION_GAUGE_HONDA_FIREBLADE;
            } else {
                fprintf(stderr, "未知启动动画: %s\n", style);
                return 2;
            }
        } else if (strcmp(argv[index], "--boot-progress") == 0 && index + 1 < argc) {
            char *end = NULL;
            const long value = strtol(argv[++index], &end, 10);
            if (!end || *end != '\0' || value < 0 || value > 100) {
                fputs("--boot-progress 必须为 0..100\n", stderr);
                return 2;
            }
            preview_boot_progress = (uint8_t)value;
        } else if (strcmp(argv[index], "--language") == 0 && index + 1 < argc) {
            const char *language = argv[++index];
            if (strcmp(language, "zh") == 0) {
                preview_language_zh = true;
            } else if (strcmp(language, "en") == 0) {
                preview_language_zh = false;
            } else {
                fprintf(stderr, "未知语言: %s (zh|en)\n", language);
                return 2;
            }
        } else if (strcmp(argv[index], "--help") == 0 || strcmp(argv[index], "-h") == 0) {
            print_help(argv[0]);
            return 0;
        } else {
            fprintf(stderr, "未知参数: %s\n", argv[index]);
            print_help(argv[0]);
            return 2;
        }
    }

    if (headless && host_set_environment("SDL_VIDEODRIVER", "dummy") != 0) {
        perror("set SDL_VIDEODRIVER");
        return 1;
    }

    host_app_t app = {
        .argv = argv,
        .running = true,
    };
    s_preview_language_zh = preview_language_zh;
    init_snapshot(&app);
    app.snapshot.speed_dashboard_style = preview_dashboard_style;
    refresh_speed_snapshot(&app);

    lv_init();
    app.display = lv_sdl_window_create(display_width, display_height);
    if (!app.display) {
        fprintf(stderr, "SDL display creation failed: %s\n", SDL_GetError());
        lv_deinit();
        return 1;
    }
    lv_sdl_window_set_title(app.display, "ESP BMS LVGL Simulator");
    lv_indev_t *mouse = lv_sdl_mouse_create();
    if (!mouse) {
        fputs("SDL mouse creation failed\n", stderr);
        lv_deinit();
        return 1;
    }
    lv_indev_set_display(mouse, app.display);
    SDL_AddEventWatch(sdl_event_watch, &app);

    if (esp_bms_lvgl_ui_init(app.display, false, headless) != ESP_OK ||
        esp_bms_lvgl_ui_update(&app.snapshot) != ESP_OK) {
        fputs("真实 UI 初始化失败\n", stderr);
        SDL_DelEventWatch(sdl_event_watch, &app);
        lv_deinit();
        return 1;
    }
    bool boot_preview_active = false;
    if (preview_boot_style >= 0) {
        app.snapshot.boot_animation_style = (uint8_t)preview_boot_style;
        if (esp_bms_lvgl_ui_boot_start(&app.snapshot) != ESP_OK ||
            esp_bms_lvgl_ui_boot_update(preview_boot_progress,
                                        preview_boot_progress >= 90U
                                            ? "SYSTEM READY"
                                            : "GPS CHECK") != ESP_OK) {
            fputs("启动动画预览失败\n", stderr);
            SDL_DelEventWatch(sdl_event_watch, &app);
            lv_deinit();
            return 1;
        }
        boot_preview_active = true;
    } else if (esp_bms_lvgl_ui_set_page(preview_page, false) != ESP_OK) {
        fputs("页面初始化失败\n", stderr);
        SDL_DelEventWatch(sdl_event_watch, &app);
        lv_deinit();
        return 1;
    }
    if (headless && !screenshot_path && preview_boot_style < 0 &&
        !run_headless_feature_matrix(&app)) {
        fputs("GPS/启动动画功能矩阵失败\n", stderr);
        SDL_DelEventWatch(sdl_event_watch, &app);
        lv_deinit();
        return 1;
    }
    if (!companion_frame_load()) {
        fputs("companion test frame rejected\n", stderr);
        lv_deinit();
        return 1;
    }
    const char *host_ble_endpoint = getenv("ESP_BMS_SIMULATOR_BLE_ENDPOINT");
    if (host_ble_endpoint && host_ble_endpoint[0] != '\0') {
        app.host_ble = esp_bms_host_ble_client_create(host_ble_endpoint);
        if (app.host_ble) {
            esp_bms_host_ble_client_prepare_snapshot(app.host_ble, &app.snapshot);
            (void)esp_bms_lvgl_ui_update(&app.snapshot);
            fprintf(stderr, "simulator: host BLE bridge connected at %s\n", host_ble_endpoint);
        } else {
            fprintf(stderr, "simulator: failed to connect host BLE bridge at %s\n",
                    host_ble_endpoint);
        }
    }
    print_help(argv[0]);
    unsigned frame = 0U;
    unsigned stress_updates = 0U;
    uint32_t last_host_ble_tick = SDL_GetTicks();
    const unsigned frame_limit = headless ? (screenshot_path ? 120U : 360U) : UINT32_MAX;
    while (app.running && frame < frame_limit) {
        lv_timer_handler();
        if (!app.running) {
            break;
        }

        host_command_t command = app.pending_command;
        app.pending_command = HOST_COMMAND_NONE;
        bool snapshot_changed = apply_command(&app, command);
        snapshot_changed = process_ui_action(&app) || snapshot_changed;
        if (app.host_ble) {
            const uint32_t now = SDL_GetTicks();
            if (esp_bms_host_ble_client_tick(app.host_ble, &app.snapshot,
                                             now - last_host_ble_tick)) {
                app.controller_speed_kmh_deci = app.snapshot.controller_speed_deci_units;
                refresh_speed_snapshot(&app);
                snapshot_changed = true;
            }
            last_host_ble_tick = now;
        }

        if (headless && !screenshot_path && preview_boot_style < 0) {
            if (stress_updates < 300U) {
                app.speed_kmh_deci = (uint16_t)((stress_updates * 37U) % 1801U);
                app.snapshot.controller_temp_c = 35 + (int16_t)(stress_updates % 40U);
                app.snapshot.motor_temp_c = 45 + (int16_t)(stress_updates % 45U);
                app.snapshot.controller_gear = (uint8_t)((stress_updates % 6U) + 1U);
                app.snapshot.gps_local_minute = (uint8_t)(stress_updates % 60U);
                refresh_speed_snapshot(&app);
                if (esp_bms_lvgl_ui_set_page(
                        (stress_updates & 1U) == 0U ? ESP_BMS_LVGL_PAGE_BATTERY
                                                   : ESP_BMS_LVGL_PAGE_GPS,
                        false) != ESP_OK) {
                    fputs("页面压力切换失败\n", stderr);
                    run_ok = false;
                    app.running = false;
                }
                snapshot_changed = true;
                ++stress_updates;
            }
        }

        if (snapshot_changed) {
            if (esp_bms_lvgl_ui_update(&app.snapshot) != ESP_OK) {
                fputs("真实 UI 快照更新失败\n", stderr);
                run_ok = false;
                app.running = false;
            }
        }
        lv_delay_ms(5);
        ++frame;
    }

    if (screenshot_path && !save_screenshot(app.display, screenshot_path)) {
        run_ok = false;
    }
    if (boot_preview_active &&
        esp_bms_lvgl_ui_boot_finish(&app.snapshot) != ESP_OK) {
        run_ok = false;
    }
    const int32_t final_display_width = lv_display_get_horizontal_resolution(app.display);
    const int32_t final_display_height = lv_display_get_vertical_resolution(app.display);
    SDL_DelEventWatch(sdl_event_watch, &app);
    if (!app.sdl_quit_seen) {
        lv_deinit();
    }
    esp_bms_host_ble_client_destroy(app.host_ble);
    if (headless && frame == frame_limit) {
        printf("headless smoke passed: %ldx%ld, %u frames\n",
               (long)final_display_width,
               (long)final_display_height,
               frame);
        if (!screenshot_path) {
            puts("GPS/controller capability matrix: passed");
#if ESP_BMS_FEATURE_DASHBOARD_FIREBLADE
            puts("boot animations: charge + S1000RR sweep + Fireblade sweep passed");
            printf("fireblade stress updates: %u\n", stress_updates);
            if (stress_updates != 300U) {
                run_ok = false;
            }
#else
            puts("boot animations: charge + S1000RR sweep passed");
#endif
        }
        printf("remaining range: %u km (%s)\n",
               app.snapshot.remaining_range_km,
               app.snapshot.remaining_range_valid ? "valid" : "invalid");
    }
    return run_ok ? 0 : 1;
}

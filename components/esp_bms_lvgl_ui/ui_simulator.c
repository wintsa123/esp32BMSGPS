/*
 * UI 模块: simulator
 * 由 ui_split.py 从 esp_bms_lvgl_ui.c 拆分生成（按功能模块）。
 */
#include "esp_bms_lvgl_ui_internal.h"

#if ESP_BMS_LVGL_UI_SIMULATOR
extern bool settings_bms_ble_simulator_activate_relative_y(int32_t relative_y);

static uint32_t simulator_object_count(const lv_obj_t *obj)
{
    if (!obj) {
        return 0U;
    }
    uint32_t count = 1U;
    const uint32_t child_count = lv_obj_get_child_count(obj);
    for (uint32_t index = 0U; index < child_count; ++index) {
        count += simulator_object_count(lv_obj_get_child(obj, index));
    }
    return count;
}

uint32_t esp_bms_lvgl_ui_simulator_object_count(void)
{
    return simulator_object_count(s_ui.root);
}

uint8_t esp_bms_lvgl_ui_simulator_static_cache_count(void)
{
    return s_ui.battery_static_cache.active ? 1U : 0U;
}

static bool simulator_soc_color_smoke(void)
{
    return lv_color_eq(dashboard_soc_fill_color(60U, true, false), COLOR_STATUS_OK) &&
           lv_color_eq(dashboard_soc_fill_color(59U, true, false), COLOR_WARN) &&
           lv_color_eq(dashboard_soc_fill_color(29U, true, false), COLOR_BAD) &&
           lv_color_eq(dashboard_soc_fill_color(0U, false, false), COLOR_PANEL_ALT);
}

static bool simulator_tree_has_label(lv_obj_t *obj, const char *text)
{
    if (!obj || !text) {
        return false;
    }
    if (lv_obj_check_type(obj, &lv_label_class) &&
        strcmp(lv_label_get_text(obj), text) == 0) {
        return true;
    }
    const uint32_t child_count = lv_obj_get_child_count(obj);
    for (uint32_t index = 0U; index < child_count; ++index) {
        if (simulator_tree_has_label(lv_obj_get_child(obj, (int32_t)index), text)) {
            return true;
        }
    }
    return false;
}

static bool simulator_controller_gear_smoke(void)
{
    return strcmp(controller_gear_text(0U, true, true), "N") == 0 &&
           strcmp(controller_gear_text(1U, true, true), "D") == 0 &&
           strcmp(controller_gear_text(2U, true, true), "R") == 0 &&
           strcmp(controller_gear_text(3U, true, true), "-") == 0 &&
           strcmp(controller_gear_text(0U, false, true), "-") == 0 &&
           strcmp(controller_gear_text(0U, true, false), "-") == 0;
}

static bool simulator_native_bms_portrait_smoke(void)
{
    return !dashboard_page_content_ready(ESP_BMS_LVGL_PAGE_BATTERY) ||
           !bms_native_portrait_enabled() ||
           (s_ui.battery_page && s_ui.soc_battery_level && s_ui.soc && s_ui.pack_voltage &&
            s_ui.current &&
            s_ui.capacity && s_ui.remaining_range_value && s_ui.bms_running_time &&
            simulator_tree_has_label(s_ui.battery_page, "BMS") &&
            simulator_tree_has_label(s_ui.battery_page, s_ui.bms_capacity_buf) &&
            simulator_tree_has_label(s_ui.battery_page, s_ui.bms_range_buf) &&
            simulator_tree_has_label(s_ui.battery_page, s_ui.bms_running_time_buf));
}

static bool simulator_native_speed_dashboard_smoke(void)
{
    if (!dashboard_page_content_ready(ESP_BMS_LVGL_PAGE_GPS)) {
        return true;
    }
    const bool native_controller_layout =
        (s_ui.width == 320 && s_ui.height == 480) ||
        (s_ui.width == 480 && s_ui.height == 320);
    if (!native_controller_layout) {
        return true;
    }
    const bool controller_ready =
        !s_ui.controller_page ||
        (s_ui.controller_speed && s_ui.controller_speed_unit && s_ui.controller_gear &&
         s_ui.controller_power && s_ui.controller_rpm && s_ui.controller_temp &&
         s_ui.controller_motor_temp);
    return controller_ready;
}

static bool simulator_native_bms_landscape_smoke(void)
{
    if (!dashboard_page_content_ready(ESP_BMS_LVGL_PAGE_BATTERY) ||
        s_ui.width != 480 || s_ui.height != 320) {
        return true;
    }
    return s_ui.native_bms_dashboard && s_ui.pack_voltage_unit && s_ui.current_unit &&
           s_ui.bms_cycle_capacity &&
           strcmp(lv_label_get_text(s_ui.pack_voltage_unit), "V") == 0 &&
           strcmp(lv_label_get_text(s_ui.current_unit), "A") == 0 &&
           simulator_tree_has_label(s_ui.battery_page, s_ui.bms_cycle_capacity_buf);
}

static esp_bms_boot_animation_style_t simulator_expected_native_style(const esp_bms_instrument_theme_t *theme)
{
    if (ESP_BMS_FEATURE_DASHBOARD_S1000RR && strcmp(theme->id, "s1000rr") == 0) {
        return ESP_BMS_BOOT_ANIMATION_GAUGE_S1000RR;
    }
    if (ESP_BMS_FEATURE_DASHBOARD_FIREBLADE && strcmp(theme->id, "fireblade") == 0) {
        return ESP_BMS_BOOT_ANIMATION_GAUGE_HONDA_FIREBLADE;
    }
    return ESP_BMS_BOOT_ANIMATION_CHARGE;
}

bool esp_bms_lvgl_ui_simulator_instrument_matches(const esp_bms_instrument_theme_t *theme)
{
    const instrument_view_t *view = &s_ui.instrument_dashboard;
    const esp_bms_boot_animation_style_t style = simulator_expected_native_style(theme);
    if (style != ESP_BMS_BOOT_ANIMATION_CHARGE) {
        lv_obj_t *page = native_instrument_page(style);
        return page && lv_obj_get_parent(page) == s_ui.gps_page &&
               !lv_obj_has_flag(page, LV_OBJ_FLAG_HIDDEN) &&
               (!view->object || lv_obj_has_flag(view->object, LV_OBJ_FLAG_HIDDEN)) &&
               (!s_ui.controller_page || lv_obj_has_flag(s_ui.controller_page, LV_OBJ_FLAG_HIDDEN));
    }
    if (native_instrument_page(ESP_BMS_BOOT_ANIMATION_GAUGE_S1000RR) ||
        native_instrument_page(ESP_BMS_BOOT_ANIMATION_GAUGE_HONDA_FIREBLADE)) {
        return false;
    }
    if (!instrument_theme_available(theme) && ESP_BMS_FEATURE_DASHBOARD_CONTROLLER) {
        return s_ui.controller_page && !lv_obj_has_flag(s_ui.controller_page, LV_OBJ_FLAG_HIDDEN) &&
               (!view->object || lv_obj_has_flag(view->object, LV_OBJ_FLAG_HIDDEN));
    }
    return view->object && !lv_obj_has_flag(view->object, LV_OBJ_FLAG_HIDDEN) &&
           (!s_ui.controller_page || lv_obj_has_flag(s_ui.controller_page, LV_OBJ_FLAG_HIDDEN)) &&
           (!instrument_theme_available(theme) ||
            (view->theme.layout == theme->layout &&
             view->theme.background_rgb == theme->background_rgb &&
             view->theme.foreground_rgb == theme->foreground_rgb &&
             view->theme.accent_rgb == theme->accent_rgb &&
             view->theme.warning_rgb == theme->warning_rgb));
}

bool esp_bms_lvgl_ui_simulator_boot_matches(const esp_bms_instrument_theme_t *theme,
                                           uint8_t progress_percent)
{
    if (!s_ui.boot_active || !s_ui.boot_overlay) {
        return false;
    }
    const instrument_view_t *view = &s_ui.boot_instrument;
    const esp_bms_boot_animation_style_t style = simulator_expected_native_style(theme);
    if (s_ui.boot_native_style != style) {
        return false;
    }
    if (style != ESP_BMS_BOOT_ANIMATION_CHARGE) {
        const bool bmw = style == ESP_BMS_BOOT_ANIMATION_GAUGE_S1000RR;
        const bool intro = progress_percent < 40U;
        const bool show_rr = bmw && intro && progress_percent >= 32U;
        lv_obj_t *page = native_instrument_page(style);
        if (view->object || !s_ui.boot_brand_mark || (s_ui.boot_rr_mark != NULL) != bmw ||
            lv_obj_has_flag(s_ui.boot_brand_mark, LV_OBJ_FLAG_HIDDEN) != (!intro || show_rr) ||
            (bmw && lv_obj_has_flag(s_ui.boot_rr_mark, LV_OBJ_FLAG_HIDDEN) == show_rr)) {
            return false;
        }
        if (intro) {
            return !page || lv_obj_has_flag(page, LV_OBJ_FLAG_HIDDEN);
        }
        if (!page || lv_obj_get_parent(page) != s_ui.boot_overlay ||
            lv_obj_has_flag(page, LV_OBJ_FLAG_HIDDEN)) {
            return false;
        }
        const uint32_t sweep = ((uint32_t)(progress_percent - 40U) * 100U) / 60U;
        const uint32_t phase = sweep <= 50U ? sweep * 2U : (100U - sweep) * 2U;
        const uint32_t maximum = s_ui.boot_speed_unit == ESP_BMS_SPEED_UNIT_MPH ? 1200U : 1800U;
        lv_obj_t *label = NULL;
#if ESP_BMS_FEATURE_DASHBOARD_S1000RR
        if (bmw) {
            label = s_ui.speed;
        }
#endif
#if ESP_BMS_FEATURE_DASHBOARD_FIREBLADE
        if (!bmw) {
            label = s_ui.fireblade_speed;
        }
#endif
        char speed[8];
        snprintf(speed, sizeof(speed), "%u", (unsigned)((maximum * phase / 100U + 5U) / 10U));
        return label && strcmp(lv_label_get_text(label), speed) == 0;
    }
    if (theme->layout != ESP_BMS_INSTRUMENT_LAYOUT_ARC &&
        theme->layout != ESP_BMS_INSTRUMENT_LAYOUT_BAR) {
        char progress[6];
        snprintf(progress, sizeof(progress), "%u%%", (unsigned)progress_percent);
        return !view->object && s_ui.boot_progress &&
               strcmp(lv_label_get_text(s_ui.boot_progress), progress) == 0;
    }
    const uint32_t maximum = s_ui.boot_speed_unit == ESP_BMS_SPEED_UNIT_MPH ? 1200U : 1800U;
    const uint32_t phase = progress_percent <= 50U ? progress_percent * 2U :
                                                       (100U - progress_percent) * 2U;
    return view->object && view->sweep && view->theme.layout == theme->layout &&
           view->speed_deci == (int32_t)(maximum * phase / 100U);
}

bool esp_bms_lvgl_ui_simulator_snapshot_matches(const esp_bms_dashboard_snapshot_t *snapshot)
{
    return snapshot && UI_FLAG(LAST_SNAPSHOT_VALID) && !UI_FLAG(DEFERRED_SNAPSHOT_VALID) &&
           memcmp(&s_ui.last_snapshot, snapshot, sizeof(s_ui.last_snapshot)) == 0 &&
           simulator_soc_color_smoke() && simulator_controller_gear_smoke() &&
           simulator_native_bms_portrait_smoke() &&
           simulator_native_bms_landscape_smoke() && simulator_native_speed_dashboard_smoke();
}

static bool simulator_page_transition_smoke(void)
{
    if (!s_ui.pages || !s_ui.page_transition_battery || !s_ui.page_transition_gps ||
        !s_ui.page_transition_battery_card || !s_ui.page_transition_gps_card ||
        !s_ui.page_transition_navigation || !s_ui.page_transition_navigation_card ||
        !s_ui.battery_page || !s_ui.gps_page || !s_ui.navigation_page) {
        return false;
    }

    move_to_page(ESP_BMS_LVGL_PAGE_BATTERY, false);
    page_transition_show();
    lv_obj_update_layout(s_ui.pages);
    const int32_t last_x = page_last_scroll_x();
    const int32_t cast_x = s_ui.width * (s_ui.speed_page_renderable ? 2 : 1);
    const int32_t music_x = cast_x + (s_ui.cast_page ? s_ui.width : 0);
    const int32_t navigation_x = music_x + (s_ui.music_page ? s_ui.width : 0);
    const char *music_transition_title =
#if MEDIA_HID_PAGE_ENABLED
        "HID";
#else
        "MUSIC";
#endif
    const bool transition_pages =
        page_transition_active() &&
        lv_obj_get_style_bg_opa(s_ui.page_transition_battery, LV_PART_MAIN) == LV_OPA_TRANSP &&
        lv_color_eq(lv_obj_get_style_bg_color(s_ui.page_transition_battery_card, LV_PART_MAIN),
                    COLOR_DASHBOARD_BG) &&
        lv_obj_get_style_bg_opa(s_ui.page_transition_battery_card, LV_PART_MAIN) == LV_OPA_COVER &&
        lv_obj_get_x(s_ui.page_transition_battery_card) == 0 &&
        lv_obj_get_y(s_ui.page_transition_battery_card) == 0 &&
        lv_obj_get_width(s_ui.page_transition_battery_card) == s_ui.width &&
        lv_obj_get_height(s_ui.page_transition_battery_card) == s_ui.height &&
        lv_obj_has_flag(s_ui.battery_page, LV_OBJ_FLAG_HIDDEN) &&
        lv_obj_has_flag(s_ui.gps_page, LV_OBJ_FLAG_HIDDEN) &&
        !lv_obj_has_flag(s_ui.page_transition_battery, LV_OBJ_FLAG_HIDDEN) &&
        !lv_obj_has_flag(s_ui.page_transition_gps, LV_OBJ_FLAG_HIDDEN) &&
        (!s_ui.speed_page_renderable ||
         lv_obj_get_x(s_ui.page_transition_gps) == s_ui.width) &&
        (!s_ui.page_transition_cast ||
         lv_obj_get_x(s_ui.page_transition_cast) == cast_x) &&
        (!s_ui.page_transition_music ||
         lv_obj_get_x(s_ui.page_transition_music) == music_x) &&
        lv_obj_get_x(s_ui.page_transition_navigation) == navigation_x &&
        lv_obj_has_flag(s_ui.navigation_page, LV_OBJ_FLAG_HIDDEN) &&
        !lv_obj_has_flag(s_ui.page_transition_navigation, LV_OBJ_FLAG_HIDDEN) &&
        simulator_tree_has_label(s_ui.page_transition_navigation, "NAV") &&
        simulator_tree_has_label(s_ui.page_transition_battery, "BMS") &&
        simulator_tree_has_label(s_ui.page_transition_gps, "仪表") &&
        (!s_ui.page_transition_cast ||
         simulator_tree_has_label(s_ui.page_transition_cast, "投屏")) &&
        (!s_ui.page_transition_music ||
         simulator_tree_has_label(s_ui.page_transition_music, music_transition_title));
    const bool scroll_bounds_preserved = lv_obj_get_scroll_right(s_ui.pages) == last_x;
    lv_timer_handler();
    lv_delay_ms(PAGE_TRANSITION_CARD_ANIM_MS + 20U);
    lv_timer_handler();
    lv_obj_update_layout(s_ui.pages);
    const bool compact =
        lv_obj_get_x(s_ui.page_transition_battery_card) == PAGE_TRANSITION_CARD_MARGIN &&
        lv_obj_get_y(s_ui.page_transition_battery_card) == PAGE_TRANSITION_CARD_MARGIN &&
        lv_obj_get_width(s_ui.page_transition_battery_card) ==
            s_ui.width - (PAGE_TRANSITION_CARD_MARGIN * 2) &&
        lv_obj_get_height(s_ui.page_transition_battery_card) ==
            s_ui.height - (PAGE_TRANSITION_CARD_MARGIN * 2);
    page_transition_expand(ESP_BMS_LVGL_PAGE_BATTERY);
    const bool expanding = UI_FLAG(SETTLING) && page_transition_active();
    lv_timer_handler();
    lv_delay_ms(PAGE_TRANSITION_CARD_ANIM_MS + 20U);
    lv_timer_handler();
    const bool restored = !page_transition_active() &&
                          !UI_FLAG(SETTLING) &&
                          dashboard_page_content_ready(ESP_BMS_LVGL_PAGE_BATTERY) &&
                          !dashboard_page_content_ready(ESP_BMS_LVGL_PAGE_GPS) &&
                          !dashboard_page_content_ready(ESP_BMS_LVGL_PAGE_CAST) &&
                          !dashboard_page_content_ready(ESP_BMS_LVGL_PAGE_MUSIC) &&
                          !dashboard_page_content_ready(ESP_BMS_LVGL_PAGE_NAVIGATION) &&
                          !lv_obj_has_flag(s_ui.navigation_page, LV_OBJ_FLAG_HIDDEN) &&
                          lv_obj_has_flag(s_ui.page_transition_navigation, LV_OBJ_FLAG_HIDDEN) &&
                          !lv_obj_has_flag(s_ui.battery_page, LV_OBJ_FLAG_HIDDEN) &&
                          !lv_obj_has_flag(s_ui.gps_page, LV_OBJ_FLAG_HIDDEN) &&
                          (!s_ui.cast_page ||
                           !lv_obj_has_flag(s_ui.cast_page, LV_OBJ_FLAG_HIDDEN)) &&
                          (!s_ui.music_page ||
                           !lv_obj_has_flag(s_ui.music_page, LV_OBJ_FLAG_HIDDEN)) &&
                          lv_obj_has_flag(s_ui.page_transition_battery,
                                          LV_OBJ_FLAG_HIDDEN) &&
                          lv_obj_has_flag(s_ui.page_transition_gps,
                                          LV_OBJ_FLAG_HIDDEN) &&
                          (!s_ui.page_transition_cast ||
                           lv_obj_has_flag(s_ui.page_transition_cast,
                                           LV_OBJ_FLAG_HIDDEN)) &&
                          (!s_ui.page_transition_music ||
                           lv_obj_has_flag(s_ui.page_transition_music,
                                           LV_OBJ_FLAG_HIDDEN));
    move_to_page(ESP_BMS_LVGL_PAGE_BATTERY, false);
    return transition_pages && scroll_bounds_preserved && compact && expanding && restored;
}

static bool simulator_navigation_page_smoke(void)
{
    const int32_t last_x = page_last_scroll_x();
    const esp_bms_lvgl_page_t previous_page = page_from_scroll_x(last_x - s_ui.width);
    move_to_page(previous_page, false);
    if (esp_bms_lvgl_ui_handle_native_gesture(ESP_BMS_LVGL_NATIVE_GESTURE_SWIPE_RIGHT) != ESP_OK ||
        s_ui.page != ESP_BMS_LVGL_PAGE_NAVIGATION ||
        esp_bms_lvgl_ui_companion_page() != 1 ||
        !simulator_tree_has_label(s_ui.navigation_page, "等待同步路线") ||
        esp_bms_lvgl_ui_handle_native_gesture(ESP_BMS_LVGL_NATIVE_GESTURE_SWIPE_LEFT) != ESP_OK ||
        s_ui.page != previous_page) {
        return false;
    }

    move_to_page(ESP_BMS_LVGL_PAGE_GPS, false);
    if (esp_bms_lvgl_ui_companion_page() != -1 ||
        esp_bms_lvgl_ui_companion(1, "select", 0, 0, 0, 0, NULL, 0) != ESP_OK ||
        s_ui.page != ESP_BMS_LVGL_PAGE_NAVIGATION ||
        esp_bms_lvgl_ui_set_page(ESP_BMS_LVGL_PAGE_NAVIGATION, false) != ESP_OK ||
        esp_bms_lvgl_ui_stable_data_source() != ESP_BMS_LVGL_DATA_SOURCE_NONE) {
        return false;
    }

    const uint8_t frame[] = { 0x1b }; /* 同色的两个像素模拟手机画面。 */
    if (esp_bms_lvgl_ui_companion(1, "begin", 1, 2, 1, 0, NULL, 0) != ESP_OK ||
        esp_bms_lvgl_ui_companion(1, "chunk", 1, 0, 0, 0, frame, sizeof(frame)) != ESP_OK ||
        esp_bms_lvgl_ui_companion(1, "commit", 1, 0, 0, 0, NULL, 0) != ESP_OK ||
        !lv_obj_check_type(lv_obj_get_child(s_ui.navigation_page, -1), &lv_image_class)) {
        return false;
    }
    if (esp_bms_lvgl_ui_companion(1, "clear", 0, 0, 0, 0, NULL, 0) != ESP_OK ||
        lv_obj_check_type(lv_obj_get_child(s_ui.navigation_page, -1), &lv_image_class) ||
        !simulator_tree_has_label(s_ui.navigation_page, "等待同步路线")) {
        return false;
    }

    move_to_page(ESP_BMS_LVGL_PAGE_MUSIC, false);
    return esp_bms_lvgl_ui_companion_page() == 0 &&
           !dashboard_page_content_ready(ESP_BMS_LVGL_PAGE_NAVIGATION);
}

static bool simulator_music_marquee_smoke(void)
{
    const uint32_t track = 20;
    const uint16_t viewport = s_ui.width * 7 / 8;
    const uint16_t width = (viewport + 25U) & ~1U;
    const uint16_t height = ((s_ui.height - 120) * 36 + 99) / 100 -
                            (s_ui.height - 120) * 17 / 100;
    const uint16_t count = width * height;
    const uint8_t title[] = { 0xf7, count & 255U, count >> 8 };
    const uint8_t line[] = { 0x98 }; /* 模拟旧歌词包和短歌名。 */
    lv_obj_t *old_page = lv_obj_get_child(s_ui.music_page, -1);
    if (esp_bms_lvgl_ui_companion_music(1, 2, 2, 10, 1, 0, line, sizeof(line)) != ESP_OK ||
        esp_bms_lvgl_ui_companion_music(0, 2, track, 0, 0, 0, NULL, 0) != ESP_OK ||
        (4096U * height > 153600U &&
         esp_bms_lvgl_ui_companion_music(1, 0, track, 4096, height, 0, title, 1) != ESP_ERR_INVALID_ARG) ||
        esp_bms_lvgl_ui_companion_music(1, 2, 2, 0, 0, 0, NULL, 0) != ESP_OK ||
        esp_bms_lvgl_ui_companion_music(3, 1, 2, 0, 0, 0, NULL, 0) != ESP_ERR_INVALID_STATE ||
        esp_bms_lvgl_ui_companion_music(2, 0, 2, 0, 0, 0, NULL, 0) != ESP_ERR_INVALID_STATE ||
        esp_bms_lvgl_ui_companion_music(1, 0, track, width, height, 0, title, 1) != ESP_OK ||
        esp_bms_lvgl_ui_companion_music(1, 1, track, 0, 0, 0, NULL, 0) != ESP_OK ||
        esp_bms_lvgl_ui_companion_music(2, 0, track, 0, 0, 0, NULL, 0) != ESP_ERR_INVALID_STATE ||
        lv_obj_get_child(s_ui.music_page, -1) != old_page || lv_obj_get_child_count(old_page) != 8 ||
        esp_bms_lvgl_ui_companion_music(1, 0, track, width + 2U, height, 1, title + 1, 2) != ESP_ERR_INVALID_ARG ||
        esp_bms_lvgl_ui_companion_music(1, 0, track, width, height, 1, title + 1, 2) != ESP_OK ||
        esp_bms_lvgl_ui_companion_music(2, 0, track, 0, 0, 0, NULL, 0) != ESP_OK) {
        return false;
    }
    lv_obj_t *view = lv_obj_get_child(s_ui.music_page, -1);
    lv_obj_t *clip = lv_obj_get_child(view, -1);
    lv_obj_t *strip = lv_obj_get_child(clip, 0);
    if (!strip || !lv_obj_check_type(strip, &lv_image_class)) return false;
    lv_obj_update_layout(clip);
    const lv_anim_t *anim = lv_anim_get(strip, NULL);
    if (lv_obj_get_child_count(view) != 7 || !anim || anim->end_value != -(int32_t)(width - viewport) ||
        anim->reverse_duration == 0 || lv_obj_get_width(clip) != viewport || lv_obj_get_height(clip) != height ||
        lv_obj_get_y(clip) != (s_ui.height - 120) * 17 / 100 || lv_obj_has_flag(clip, LV_OBJ_FLAG_OVERFLOW_VISIBLE)) {
        return false;
    }
    lv_obj_set_x(strip, -10);
    if (esp_bms_lvgl_ui_companion_music(1, 2, track, 10, 1, 0, line, sizeof(line)) != ESP_OK ||
        lv_obj_get_child_count(view) != 7 || lv_obj_get_child(view, -1) != clip) return false;
    lv_obj_update_layout(clip);
    if (lv_obj_get_x(strip) != -10 || lv_anim_get(strip, NULL) != anim) return false;

    /* The committed title survives rebuilding the page. */
    move_to_page(ESP_BMS_LVGL_PAGE_NAVIGATION, false);
    move_to_page(ESP_BMS_LVGL_PAGE_MUSIC, false);
    if (esp_bms_lvgl_ui_companion_music(3, 2, track, 0, 0, 0, NULL, 0) != ESP_OK) return false;
    view = lv_obj_get_child(s_ui.music_page, -1);
    clip = lv_obj_get_child(view, -1);
    strip = lv_obj_get_child(clip, 0);
    if (!strip || !lv_anim_get(strip, NULL) || lv_obj_get_child_count(view) != 7) return false;

    /* A short title replaces the animated one at commit. */
    if (esp_bms_lvgl_ui_companion_music(0, 2, track + 1, 0, 0, 0, NULL, 0) != ESP_OK ||
        esp_bms_lvgl_ui_companion_music(1, 0, track + 1, 10, 1, 0, line, sizeof(line)) != ESP_OK ||
        esp_bms_lvgl_ui_companion_music(1, 1, track + 1, 0, 0, 0, NULL, 0) != ESP_OK ||
        esp_bms_lvgl_ui_companion_music(2, 0, track + 1, 0, 0, 0, NULL, 0) != ESP_OK) return false;
    clip = lv_obj_get_child(view, -1);
    strip = lv_obj_get_child(clip, 0);
    return lv_obj_get_child_count(view) == 7 && strip && lv_obj_check_type(strip, &lv_image_class) &&
           !lv_anim_get(strip, NULL);
}

static uint32_t simulator_music_tick;

static uint32_t simulator_music_get_tick(void)
{
    return simulator_music_tick;
}

static bool simulator_music_lifetime_smoke(void)
{
    const lv_tick_get_cb_t saved_clock = lv_tick_get_cb();
    simulator_music_tick = lv_tick_get();
    lv_tick_set_cb(simulator_music_get_tick);
    bool playing = false;
    simulator_music_tick += 30000U;
    bool ok = esp_bms_lvgl_ui_companion(0, "ping", 0, 0, 0, 0, NULL, 0) == ESP_OK;
    simulator_music_tick += 16000U;
    ok = ok && companion_music_playing(&playing) && playing &&
         esp_bms_lvgl_ui_companion_music(0, 1, 1, 0, 0, 0, NULL, 0) == ESP_OK &&
         esp_bms_lvgl_ui_companion_music(1, 0, 1, 0, 0, 0, NULL, 0) == ESP_OK &&
         esp_bms_lvgl_ui_companion_music(1, 1, 1, 0, 0, 0, NULL, 0) == ESP_OK;
    simulator_music_tick += 15000U;
    ok = ok && esp_bms_lvgl_ui_companion_music(2, 0, 1, 0, 0, 0, NULL, 0) == ESP_ERR_INVALID_STATE &&
         companion_music_playing(&playing) && playing;
    simulator_music_tick += 30000U;
    ok = ok && esp_bms_lvgl_ui_companion_music(3, 2, 21, 0, 0, 0, NULL, 0) == ESP_ERR_INVALID_STATE &&
         !companion_music_playing(&playing);
    lv_tick_set_cb(saved_clock);

    /* 重连可使用新的曲目标识。尺寸改变会使之前提交的数据失效。 */
    ok = ok && esp_bms_lvgl_ui_companion_music(0, 1, 1, 0, 0, 0, NULL, 0) == ESP_OK &&
         esp_bms_lvgl_ui_companion_music(1, 0, 1, 0, 0, 0, NULL, 0) == ESP_OK &&
         esp_bms_lvgl_ui_companion_music(1, 1, 1, 0, 0, 0, NULL, 0) == ESP_OK &&
         esp_bms_lvgl_ui_companion_music(2, 0, 1, 0, 0, 0, NULL, 0) == ESP_OK &&
         companion_music_playing(&playing) && !playing;
    const int32_t saved_width = s_ui.width;
    s_ui.width += 2;
    ok = ok && esp_bms_lvgl_ui_companion(0, "ping", 0, 0, 0, 0, NULL, 0) == ESP_OK &&
         esp_bms_lvgl_ui_companion_music(3, 2, 1, 0, 0, 0, NULL, 0) == ESP_ERR_INVALID_STATE;
    s_ui.width = saved_width;
    return ok;
}

static bool simulator_music_progress_smoke(void)
{
    const lv_tick_get_cb_t saved_clock = lv_tick_get_cb();
    static const uint8_t title[] = { 0x1b };
    static const uint8_t progress[] = { 0x10, 0x27, 0, 0, 0xc0, 0xd4, 1, 0 };
    static const uint8_t seek[] = { 0x88, 0x13, 0, 0, 0xc0, 0xd4, 1, 0 };
    static const uint8_t no_duration[] = { 0, 0, 0, 0, 0, 0, 0, 0 };
    const uint32_t track = 90U;
    simulator_music_tick = lv_tick_get();
    lv_tick_set_cb(simulator_music_get_tick);
    uint32_t position = 0U, duration = 0U;
    bool ok = esp_bms_lvgl_ui_companion_music(0, 2, track,
                                               0, 0, 0, NULL, 0) == ESP_OK &&
              esp_bms_lvgl_ui_companion_music(1, 0, track,
                                               2, 1, 0, title, sizeof(title)) == ESP_OK &&
              esp_bms_lvgl_ui_companion_music(1, 1, track,
                                               0, 0, 0, NULL, 0) == ESP_OK &&
              esp_bms_lvgl_ui_companion_music(2, 0, track, 0, 0, 0, NULL, 0) == ESP_OK &&
              esp_bms_lvgl_ui_companion_music(4, 2, track,
                                               0, 0, 0, progress, sizeof(progress)) == ESP_OK &&
              companion_music_progress(&position, &duration) && position == 10000U && duration == 120000U &&
              simulator_tree_has_label(s_ui.music_page, "0:10") &&
              simulator_tree_has_label(s_ui.music_page, "2:00");
    simulator_music_tick += 2500U;
    ok = ok && companion_music_progress(&position, &duration) && position == 12500U && duration == 120000U;
    ok = ok && esp_bms_lvgl_ui_companion_music(3, 1, track, 0, 0, 0, NULL, 0) == ESP_OK;
    ok = ok && simulator_tree_has_label(s_ui.music_page, "0:12");
    simulator_music_tick += 3000U;
    ok = ok && companion_music_progress(&position, &duration) && position == 12500U && duration == 120000U;
    ok = ok && esp_bms_lvgl_ui_companion_music(4, 1, track, 0, 0, 0,
                                                seek, sizeof(seek)) == ESP_OK &&
         companion_music_progress(&position, &duration) && position == 5000U && duration == 120000U &&
         esp_bms_lvgl_ui_companion_music(4, 1, track, 0, 0, 0,
                                         seek, sizeof(seek) - 1U) == ESP_ERR_INVALID_ARG &&
         esp_bms_lvgl_ui_companion_music(4, 1, track, 0, 0, 0,
                                         no_duration, sizeof(no_duration)) == ESP_OK &&
         !companion_music_progress(&position, &duration);
    lv_tick_set_cb(saved_clock);
    return ok;
}

bool esp_bms_lvgl_ui_simulator_music_smoke(void)
{
    const uint8_t pixels[] = { 0x1b };
    const uint8_t trailing_run[] = { 0x1b, 0xfb };
    const char *toggle_icon = LV_SYMBOL_PLAY LV_SYMBOL_PAUSE;
    const bool saved_hid = s_ui.last_snapshot.ble_media_hid_connected;
    const bool saved_suspended = s_ui.last_snapshot.ble_media_hid_suspended;
    s_ui.last_snapshot.ble_media_hid_connected = false;
    s_ui.last_snapshot.ble_media_hid_suspended = true;
    show_dashboard_view();
    move_to_page(ESP_BMS_LVGL_PAGE_GPS, false);
    bool ok = s_ui.page == ESP_BMS_LVGL_PAGE_GPS &&
        esp_bms_lvgl_ui_companion_music(0, 0, 0, 0, 0, 0, NULL, 0) == ESP_ERR_INVALID_ARG &&
        esp_bms_lvgl_ui_companion_music(0, 0, 2, 0, 0, 0, NULL, 0) == ESP_OK &&
        esp_bms_lvgl_ui_companion_music(1, 0, 2, 3, 1, 0, pixels, sizeof(pixels)) == ESP_ERR_INVALID_ARG &&
        esp_bms_lvgl_ui_companion_music(1, 0, 2, 2, 1, 0, trailing_run, sizeof(trailing_run)) == ESP_ERR_INVALID_ARG &&
        esp_bms_lvgl_ui_companion_music(1, 0, 2, 2, 1, 0, pixels, sizeof(pixels)) == ESP_OK &&
        esp_bms_lvgl_ui_companion_music(2, 0, 2, 0, 0, 0, NULL, 0) == ESP_ERR_INVALID_STATE &&
        esp_bms_lvgl_ui_companion_music(1, 1, 2, 2, 1, 0, pixels, sizeof(pixels)) == ESP_OK &&
        esp_bms_lvgl_ui_companion_music(2, 0, 2, 0, 0, 0, NULL, 0) == ESP_OK &&
        esp_bms_lvgl_ui_companion_music(3, 2, 2, 0, 0, 0, NULL, 0) == ESP_OK &&
        s_ui.page == ESP_BMS_LVGL_PAGE_GPS &&
        esp_bms_lvgl_ui_companion(0, "select", 0, 0, 0, 0, NULL, 0) == ESP_OK &&
        s_ui.page == ESP_BMS_LVGL_PAGE_MUSIC;
    move_to_page(ESP_BMS_LVGL_PAGE_MUSIC, false);
    lv_obj_t *button = s_ui.music_controls[1];
    lv_obj_t *icon = s_ui.music_control_icons[1];
    uint32_t id = 0, action = 0;
    ok = ok && button && icon &&
        esp_bms_lvgl_ui_companion_music(3, 0, 2, 0, 0, 0, NULL, 0) == ESP_OK &&
        esp_bms_lvgl_ui_companion(0, "ping", 0, 0, 0, 0, NULL, 0) == ESP_OK &&
        strcmp(lv_label_get_text(icon), toggle_icon) == 0 &&
        strcmp(lv_label_get_text(s_ui.music_status), ui_t("已连接", "Connected")) == 0 &&
        !lv_obj_has_state(button, LV_STATE_DISABLED) &&
        esp_bms_lvgl_ui_companion_music(3, 2, 2, 0, 0, 0, NULL, 0) == ESP_OK &&
        strcmp(lv_label_get_text(icon), LV_SYMBOL_PAUSE) == 0;
    if (ok) {
        lv_obj_send_event(button, LV_EVENT_CLICKED, NULL);
        esp_bms_lvgl_ui_companion_action(&id, &action);
        ok = id != 0 && action == 2 &&
            esp_bms_lvgl_ui_companion(0, "ack", id, 0, 0, 0, NULL, 0) == ESP_OK &&
            strcmp(lv_label_get_text(icon), LV_SYMBOL_PAUSE) == 0 &&
            esp_bms_lvgl_ui_companion_music(3, 1, 2, 0, 0, 0, NULL, 0) == ESP_OK &&
            strcmp(lv_label_get_text(icon), LV_SYMBOL_PLAY) == 0;
    }
    if (ok) {
        s_ui.last_snapshot.ble_media_hid_connected = true;
        s_ui.last_snapshot.ble_media_hid_suspended = false;
        lv_obj_send_event(button, LV_EVENT_CLICKED, NULL);
        esp_bms_lvgl_action_t hid_action;
        ok = esp_bms_lvgl_ui_take_action(&hid_action) == ESP_OK &&
            hid_action == ESP_BMS_LVGL_ACTION_MEDIA_PLAY_PAUSE &&
            strcmp(lv_label_get_text(icon), LV_SYMBOL_PLAY) == 0;
        esp_bms_lvgl_ui_companion_action(&id, &action);
        ok = ok && id == 0;
    }
    ok = ok && simulator_music_marquee_smoke() && simulator_music_lifetime_smoke() &&
         simulator_music_progress_smoke();
    const bool cleared = esp_bms_lvgl_ui_companion(0, "clear", 0, 0, 0, 0, NULL, 0) == ESP_OK;
    s_ui.last_snapshot.ble_media_hid_connected = saved_hid;
    s_ui.last_snapshot.ble_media_hid_suspended = saved_suspended;
    set_music_page(&s_ui.last_snapshot);
    icon = s_ui.music_control_icons[1];
    return ok && cleared && icon && strcmp(lv_label_get_text(icon), toggle_icon) == 0;
}

static bool simulator_quick_connectivity_smoke(void)
{
    const esp_bms_lvgl_action_event_t saved_event = s_ui.pending_event;
    bool passed = true;
    for (uint32_t index = 0; index < QUICK_PANEL_BUTTON_COUNT; ++index) {
        esp_bms_lvgl_action_t expected_action;
        settings_detail_id_t expected_detail;
        switch (QUICK_PANEL_ITEMS[index].kind) {
        case QUICK_ITEM_BLUETOOTH:
            expected_action = ESP_BMS_LVGL_ACTION_TOGGLE_PHONE_BLUETOOTH;
            expected_detail = SETTINGS_DETAIL_BLUETOOTH;
            break;
        case QUICK_ITEM_HOTSPOT:
            expected_action = ESP_BMS_LVGL_ACTION_ENABLE_WIFI_REPROVISIONING;
            expected_detail = SETTINGS_DETAIL_HOTSPOT;
            break;
        default:
            continue;
        }
        lv_obj_t *tile = s_ui.quick_panel_items[index];
        set_quick_panel_open(true);
        lv_obj_send_event(tile, LV_EVENT_PRESSED, NULL);
        lv_obj_send_event(tile, LV_EVENT_RELEASED, NULL);
        lv_obj_send_event(tile, LV_EVENT_CLICKED, NULL);
        esp_bms_lvgl_action_t action = ESP_BMS_LVGL_ACTION_NONE;
        (void)esp_bms_lvgl_ui_take_action(&action);
        passed = passed && action == expected_action && UI_FLAG(QUICK_PANEL_OPEN);

        lv_obj_send_event(tile, LV_EVENT_PRESSED, NULL);
        lv_obj_send_event(tile, LV_EVENT_LONG_PRESSED, NULL);
        lv_obj_send_event(tile, LV_EVENT_RELEASED, NULL);
        lv_obj_send_event(tile, LV_EVENT_CLICKED, NULL);
        (void)esp_bms_lvgl_ui_take_action(&action);
        passed = passed && action == ESP_BMS_LVGL_ACTION_NONE &&
                 s_ui.settings_detail_id == (uint8_t)expected_detail &&
                 settings_view_is_visible();
        show_dashboard_view();
    }
    s_ui.pending_event = saved_event;
    return passed;
}

static void simulator_pointer_read(lv_indev_t *indev, lv_indev_data_t *data)
{
    *data = *(lv_indev_data_t *)lv_indev_get_user_data(indev);
}

static void simulator_pointer_event(lv_indev_t *indev, int32_t x, int32_t y, lv_indev_state_t state)
{
    lv_indev_data_t *data = lv_indev_get_user_data(indev);
    data->point = (lv_point_t){ .x = x, .y = y };
    data->state = state;
    lv_indev_read(indev);
}

static bool simulator_quick_level_drag(lv_indev_t *indev, lv_obj_t *track,
                                       esp_bms_lvgl_action_t expected_action)
{
    if (!track) {
        return true;
    }
    lv_area_t area;
    lv_obj_get_coords(track, &area);
    const int32_t x = (area.x1 + area.x2) / 2;
    const int32_t y = (area.y1 + area.y2) / 2;
    const bool volume = expected_action != ESP_BMS_LVGL_ACTION_SET_BRIGHTNESS;
    const bool vertical = s_ui.width >= s_ui.height;
    const bool track_matches_orientation = vertical ? lv_area_get_height(&area) > lv_area_get_width(&area) :
                                                     lv_area_get_width(&area) > lv_area_get_height(&area);
    const lv_point_t low = vertical ? (lv_point_t){ x, area.y2 - 2 } : (lv_point_t){ area.x1 + 2, y };
    const lv_point_t high = vertical ? (lv_point_t){ x, area.y1 + 2 } : (lv_point_t){ area.x2 - 2, y };
    esp_bms_lvgl_action_event_t preview = { 0 };
    esp_bms_lvgl_action_event_t commit = { 0 };
    simulator_pointer_event(indev, low.x, low.y, LV_INDEV_STATE_PRESSED);
    const bool preview_shows_dashboard = lv_obj_get_style_bg_opa(s_ui.quick_panel, LV_PART_MAIN) == LV_OPA_TRANSP;
    (void)esp_bms_lvgl_ui_take_action_event(&preview);
    simulator_pointer_event(indev, high.x, high.y, LV_INDEV_STATE_PRESSED);
    simulator_pointer_event(indev, high.x, high.y, LV_INDEV_STATE_RELEASED);
    (void)esp_bms_lvgl_ui_take_action_event(&commit);
    const bool restored = lv_obj_get_style_bg_opa(s_ui.quick_panel, LV_PART_MAIN) == LV_OPA_COVER;
    const bool preview_ok = volume ? preview.action == ESP_BMS_LVGL_ACTION_NONE :
                                    preview.action == expected_action &&
                                    !esp_bms_lvgl_action_event_flag_get(&preview, ESP_BMS_LVGL_ACTION_EVENT_FLAG_COMMITTED);
    return track_matches_orientation && preview_ok && preview_shows_dashboard == !volume && restored &&
           commit.action == expected_action && esp_bms_lvgl_action_event_flag_get(&commit, ESP_BMS_LVGL_ACTION_EVENT_FLAG_COMMITTED) &&
           (volume ? commit.volume_percent >= 85U : preview.brightness_percent < commit.brightness_percent) &&
           UI_FLAG(QUICK_PANEL_OPEN);
}

static bool simulator_quick_rect_matches(lv_obj_t *obj, const quick_tile_rect_t *rect,
                                         const quick_tile_rect_t *expected)
{
    return rect->x == expected->x && rect->y == expected->y &&
           rect->w == expected->w && rect->h == expected->h &&
           lv_obj_get_x(obj) == rect->x && lv_obj_get_y(obj) == rect->y &&
           lv_obj_get_width(obj) == rect->w && lv_obj_get_height(obj) == rect->h;
}

static bool simulator_quick_layout_matches(const quick_panel_layout_t *layout,
                                           const quick_panel_layout_t *expected)
{
    if (!simulator_quick_rect_matches(s_ui.quick_level_group, &layout->levels, &expected->levels) ||
        lv_obj_get_style_bg_opa(s_ui.quick_level_group, LV_PART_MAIN) != LV_OPA_TRANSP ||
        lv_obj_get_parent(s_ui.quick_volume_tile) != s_ui.quick_level_group ||
        (s_ui.quick_brightness_tile && lv_obj_get_parent(s_ui.quick_brightness_tile) != s_ui.quick_level_group)) {
        return false;
    }
    for (uint32_t index = 0; index < QUICK_PANEL_BUTTON_COUNT; ++index) {
        if (!simulator_quick_rect_matches(s_ui.quick_panel_items[index], &layout->items[index],
                                          &expected->items[index])) {
            return false;
        }
    }
    return true;
}

static void simulator_quick_apply_layout(const quick_panel_layout_t *layout)
{
    lv_anim_delete(s_ui.quick_level_group, NULL);
    lv_obj_set_pos(s_ui.quick_level_group, layout->levels.x, layout->levels.y);
    lv_obj_set_size(s_ui.quick_level_group, layout->levels.w, layout->levels.h);
    for (uint32_t index = 0; index < QUICK_PANEL_BUTTON_COUNT; ++index) {
        const quick_tile_rect_t *item = &layout->items[index];
        lv_obj_t *tile = s_ui.quick_panel_items[index];
        lv_anim_delete(tile, NULL);
        lv_obj_set_pos(tile, item->x, item->y);
        lv_obj_set_size(tile, item->w, item->h);
    }
    refresh_quick_level_layouts();
    lv_obj_update_layout(s_ui.root);
}

static bool simulator_quick_drag_tile(lv_indev_t *indev, lv_obj_t *handle, lv_obj_t *tile,
                                      int32_t dx, int32_t dy)
{
    lv_area_t area;
    lv_obj_get_coords(handle, &area);
    const int32_t x = (area.x1 + area.x2) / 2;
    const int32_t y = (area.y1 + area.y2) / 2;
    const int32_t width = lv_obj_get_width(tile);
    const int32_t height = lv_obj_get_height(tile);
    simulator_pointer_event(indev, x, y, LV_INDEV_STATE_PRESSED);
    lv_delay_ms(8);
    simulator_pointer_event(indev, x, y, LV_INDEV_STATE_PRESSED);
    const bool grabbed = s_ui.quick_drag_obj == tile;
    simulator_pointer_event(indev, x + dx, y + dy, LV_INDEV_STATE_PRESSED);
    lv_obj_update_layout(s_ui.root);
    const bool size_preserved = lv_obj_get_width(tile) == width && lv_obj_get_height(tile) == height;
    const bool group_transparent = lv_obj_get_style_bg_opa(s_ui.quick_level_group, LV_PART_MAIN) == LV_OPA_TRANSP;
    simulator_pointer_event(indev, x + dx, y + dy, LV_INDEV_STATE_RELEASED);
    lv_timer_handler();
    lv_delay_ms(QUICK_TILE_REORDER_MS + 20U);
    lv_timer_handler();
    lv_obj_update_layout(s_ui.root);
    return grabbed && size_preserved && group_transparent;
}

static bool simulator_quick_default_grid(const quick_panel_layout_t *layout, int32_t cols,
                                         int32_t rows, int32_t pitch)
{
    const quick_tile_rect_t *group = &layout->levels;
    const int32_t tile = group->w;
    const int32_t grid_width = (cols - 1) * pitch + tile;
    const int32_t grid_height = (rows - 1) * pitch + tile;
    if (tile <= 0 || pitch <= tile || grid_width > s_ui.width || grid_height > s_ui.height ||
        group->x != (s_ui.width - grid_width) / 2 || group->y != (s_ui.height - grid_height) / 2) {
        return false;
    }

    // 组合从左上角占据连续两行，普通按钮各占一个独立格子。
    uint32_t occupied = 1U | (1U << cols);
    for (uint32_t index = 0; index < QUICK_PANEL_BUTTON_COUNT; ++index) {
        const quick_tile_rect_t *item = &layout->items[index];
        const int32_t dx = item->x - group->x;
        const int32_t dy = item->y - group->y;
        if (item->w != tile || item->h != tile || dx < 0 || dy < 0 ||
            dx % pitch != 0 || dy % pitch != 0 || dx / pitch >= cols || dy / pitch >= rows) {
            return false;
        }
        const uint32_t slot = 1U << ((dy / pitch) * cols + dx / pitch);
        if ((occupied & slot) != 0) {
            return false;
        }
        occupied |= slot;
    }
    return simulator_quick_layout_matches(layout, layout);
}

static bool simulator_quick_levels_reorder(lv_indev_t *indev)
{
    quick_panel_layout_t *layout = quick_layout_ensure_current();
    const quick_panel_layout_t saved = *layout;
    const bool rendered_layout = simulator_quick_layout_matches(layout, &saved);
    layout->valid = false;
    const quick_panel_layout_t initial = *quick_layout_ensure_current();
    simulator_quick_apply_layout(layout);
    const bool portrait = s_ui.width < s_ui.height;
    const int32_t cols = portrait ? 2 : 4;
    const int32_t rows = portrait ? 4 : 2;
    const int32_t pitch = initial.levels.h - initial.levels.w;
    const bool default_grid = rendered_layout && simulator_quick_default_grid(layout, cols, rows, pitch);
    bool group_moved = false;
    bool ordinary_stayed = false;
    if (default_grid) {
        quick_panel_layout_t expected = initial;
        const int32_t dx = (cols - 1) * pitch;
        const int32_t dy = (rows - 2) * pitch;
        expected.levels.x += dx;
        expected.levels.y += dy;
        for (uint32_t index = 0; index < QUICK_PANEL_BUTTON_COUNT; ++index) {
            quick_tile_rect_t *item = &expected.items[index];
            if (item->x == expected.levels.x &&
                (item->y == expected.levels.y || item->y == expected.levels.y + pitch)) {
                // 保留被挤出按钮的上下顺序，填回组合让出的对应格子。
                item->x -= dx;
                item->y -= dy;
            }
        }

        set_quick_edit_mode(true);
        lv_indev_set_long_press_time(indev, 1);
        const bool group_drag = simulator_quick_drag_tile(indev, s_ui.quick_volume_tile,
                                                          s_ui.quick_level_group, dx, dy);
        group_moved = group_drag && simulator_quick_layout_matches(layout, &expected);
        if (group_moved) {
            const quick_tile_rect_t *item = &expected.items[0];
            lv_obj_t *ordinary = s_ui.quick_panel_items[0];
            const bool ordinary_drag = simulator_quick_drag_tile(indev, ordinary, ordinary,
                                                                expected.levels.x - item->x,
                                                                expected.levels.y - item->y);
            ordinary_stayed = ordinary_drag && simulator_quick_layout_matches(layout, &expected);
        }
        set_quick_edit_mode(false);
    }
    *layout = saved;
    simulator_quick_apply_layout(layout);
    if (!default_grid || !group_moved || !ordinary_stayed) {
        ESP_LOGW(TAG, "level reorder: default=%u group=%u ordinary=%u",
                 (unsigned)default_grid, (unsigned)group_moved, (unsigned)ordinary_stayed);
    }
    return default_grid && group_moved && ordinary_stayed;
}

static bool simulator_settings_return_feedback(lv_indev_t *indev, int32_t x, int32_t bottom,
                                               int32_t end_y, bool returns_home)
{
    lv_obj_t *scroll_target = s_ui.settings_detail &&
                                      !lv_obj_has_flag(s_ui.settings_detail, LV_OBJ_FLAG_HIDDEN)
                                  ? s_ui.settings_detail
                                  : s_ui.settings_carousel;
    const int32_t scroll_start = scroll_target ? lv_obj_get_scroll_y(scroll_target) : 0;
    const int32_t nav_start_y = s_ui.settings_detail_header
                                    ? lv_obj_get_y(s_ui.settings_detail_header)
                                    : 0;
    simulator_pointer_event(indev, x, bottom, LV_INDEV_STATE_PRESSED);
    simulator_pointer_event(indev, x, end_y, LV_INDEV_STATE_PRESSED);
    // 输入设备在后续定时器采样中更新圆形反馈。
    lv_timer_handler();
    lv_delay_ms(25U);
    lv_timer_handler();
    lv_obj_update_layout(s_ui.root);
    lv_obj_t *indicator = lv_obj_get_child(s_ui.settings_page, -1);
    if (indicator && (!lv_obj_has_flag(indicator, LV_OBJ_FLAG_FLOATING) ||
                      lv_obj_has_flag(indicator, LV_OBJ_FLAG_CLICKABLE) ||
                      lv_obj_get_style_radius(indicator, LV_PART_MAIN) != LV_RADIUS_CIRCLE)) {
        indicator = NULL;
    }
    const int32_t start_y = indicator ? lv_obj_get_y(indicator) : s_ui.height;
    const bool appeared = indicator && !lv_obj_has_flag(indicator, LV_OBJ_FLAG_HIDDEN) &&
                          lv_obj_get_width(indicator) > 0 &&
                          lv_obj_get_width(indicator) == lv_obj_get_height(indicator) &&
                          start_y < s_ui.height && settings_view_is_visible();
    const bool scroll_stayed = !scroll_target || lv_obj_get_scroll_y(scroll_target) == scroll_start;
    const bool nav_stayed = !s_ui.settings_detail_header ||
                            (lv_obj_get_y(s_ui.settings_detail_header) == nav_start_y &&
                             !s_ui.settings_nav_hidden);

    simulator_pointer_event(indev, x, end_y, LV_INDEV_STATE_RELEASED);
    const bool settling = indicator && lv_anim_get(indicator, NULL) && settings_view_is_visible();
    bool moved = false;
    const uint32_t started = lv_tick_get();
    while (indicator && lv_anim_get(indicator, NULL) && lv_tick_elaps(started) < 350U) {
        lv_timer_handler();
        lv_obj_update_layout(s_ui.root);
        const int32_t y = lv_obj_get_y(indicator);
        moved |= returns_home ? y < start_y : y > start_y;
        lv_delay_ms(5U);
    }
    const bool finished = indicator && !lv_anim_get(indicator, NULL) &&
                          lv_obj_has_flag(indicator, LV_OBJ_FLAG_HIDDEN);
    const bool destination = returns_home ? !settings_view_is_visible() && s_ui.page == ESP_BMS_LVGL_PAGE_BATTERY :
                                           settings_view_is_visible();
    if (!appeared || !settling || !moved || !finished || !destination || !scroll_stayed || !nav_stayed) {
        ESP_LOGW(TAG, "settings return: home=%u visible=%u anim=%u moved=%u finished=%u destination=%u scroll=%u nav=%u",
                 (unsigned)returns_home, (unsigned)appeared, (unsigned)settling, (unsigned)moved,
                 (unsigned)finished, (unsigned)destination, (unsigned)scroll_stayed,
                 (unsigned)nav_stayed);
    }
    return appeared && settling && moved && finished && destination && scroll_stayed && nav_stayed;
}

static bool simulator_settings_return_and_quick_levels_smoke(void)
{
    lv_indev_t *indev = lv_indev_create();
    if (!indev) {
        return false;
    }
    lv_indev_data_t data = { 0 };
    lv_indev_set_user_data(indev, &data);
    lv_indev_set_type(indev, LV_INDEV_TYPE_POINTER);
    lv_indev_set_display(indev, s_ui.display);
    lv_indev_set_read_cb(indev, simulator_pointer_read);
    lv_indev_set_mode(indev, LV_INDEV_MODE_EVENT);

    const esp_bms_lvgl_action_event_t saved_event = s_ui.pending_event;
    const uint8_t saved_brightness = s_ui.quick_brightness_percent;
    const int32_t x = s_ui.width / 2;
    const int32_t bottom = s_ui.height - 3;
    const int32_t end_y = bottom - RETURN_HOME_SWIPE_MIN_DY - 15;
    show_settings_view();
    lv_obj_update_layout(s_ui.root);
    const bool settings_short_retracted = simulator_settings_return_feedback(
        indev, x, bottom, bottom - RETURN_HOME_SWIPE_MIN_DY / 2, false);
    const bool settings_root_home = simulator_settings_return_feedback(indev, x, bottom, end_y, true);

    show_settings_view();
    settings_show_detail(SETTINGS_DETAIL_SYSTEM);
    lv_obj_update_layout(s_ui.root);
    simulator_pointer_event(indev, x, bottom - 32, LV_INDEV_STATE_PRESSED);
    simulator_pointer_event(indev, x, end_y - 32, LV_INDEV_STATE_PRESSED);
    simulator_pointer_event(indev, x, end_y - 32, LV_INDEV_STATE_RELEASED);
    const bool settings_scroll_stayed = settings_view_is_visible() && !s_ui.settings_restore_popup;
    const bool settings_detail_home = simulator_settings_return_feedback(indev, x, bottom, end_y, true);

    show_dashboard_view();
    set_quick_panel_open(true);
    lv_obj_update_layout(s_ui.root);
    const bool brightness_drag = simulator_quick_level_drag(indev, s_ui.quick_brightness_track,
                                                            ESP_BMS_LVGL_ACTION_SET_BRIGHTNESS);
    const esp_bms_dashboard_snapshot_t saved_snapshot = s_ui.last_snapshot;
    esp_bms_dashboard_snapshot_t connectivity_snapshot = saved_snapshot;
    esp_bms_dashboard_snapshot_flag_set(&connectivity_snapshot,
                                        ESP_BMS_DASHBOARD_FLAG_BLUETOOTH_ADVERTISING,
                                        true);
    esp_bms_dashboard_snapshot_flag_set(&connectivity_snapshot,
                                        ESP_BMS_DASHBOARD_FLAG_SETUP_AP_ENABLED,
                                        true);
    connectivity_snapshot.wifi = ESP_BMS_WIFI_SETUP_AP;
    apply_dashboard_snapshot(&connectivity_snapshot);
    uint32_t bluetooth_item_index = QUICK_PANEL_BUTTON_COUNT;
    uint32_t hotspot_item_index = QUICK_PANEL_BUTTON_COUNT;
    for (uint32_t index = 0; index < QUICK_PANEL_BUTTON_COUNT; ++index) {
        if (QUICK_PANEL_ITEMS[index].kind == QUICK_ITEM_BLUETOOTH) {
            bluetooth_item_index = index;
        } else if (QUICK_PANEL_ITEMS[index].kind == QUICK_ITEM_HOTSPOT) {
            hotspot_item_index = index;
        }
    }
    const bool connectivity_snapshot_applied =
        (bluetooth_item_index == QUICK_PANEL_BUTTON_COUNT ||
         ui_flag_get(s_ui.quick_panel_item_active_flags, bluetooth_item_index)) &&
        (hotspot_item_index == QUICK_PANEL_BUTTON_COUNT ||
         ui_flag_get(s_ui.quick_panel_item_active_flags, hotspot_item_index));
    apply_dashboard_snapshot(&saved_snapshot);
    esp_bms_dashboard_snapshot_t snapshot = s_ui.last_snapshot;
    esp_bms_dashboard_snapshot_flag_set(&snapshot, ESP_BMS_DASHBOARD_FLAG_BLUETOOTH_CONNECTED, false);
    snapshot.ble_media_hid_connected = false;
    update_quick_item_colors(&snapshot);
    lv_area_t volume;
    lv_obj_get_coords(s_ui.quick_volume_track, &volume);
    const int32_t volume_x = (volume.x1 + volume.x2) / 2;
    const int32_t volume_y = (volume.y1 + volume.y2) / 2;
    simulator_pointer_event(indev, volume_x, volume_y, LV_INDEV_STATE_PRESSED);
    simulator_pointer_event(indev, volume_x, volume_y, LV_INDEV_STATE_RELEASED);
    const bool volume_muted = s_ui.pending_event.action == ESP_BMS_LVGL_ACTION_NONE &&
                              lv_obj_has_flag(s_ui.quick_volume_fill, LV_OBJ_FLAG_HIDDEN);
    esp_bms_dashboard_snapshot_flag_set(&snapshot, ESP_BMS_DASHBOARD_FLAG_BLUETOOTH_CONNECTED, true);
    snapshot.ble_media_hid_connected = true;
    snapshot.ble_media_hid_suspended = false;
    update_quick_item_colors(&snapshot);
    const bool volume_drag = simulator_quick_level_drag(indev, s_ui.quick_volume_track,
                                                        ESP_BMS_LVGL_ACTION_SET_PHONE_VOLUME);
    const bool pair_drag = simulator_quick_levels_reorder(indev);
    update_quick_item_colors(&s_ui.last_snapshot);
    set_quick_panel_open(false);
    set_quick_brightness_value(saved_brightness, false, true);
    s_ui.pending_event = saved_event;
    lv_indev_delete(indev);
    if (!settings_short_retracted || !settings_root_home || !settings_scroll_stayed || !settings_detail_home ||
        !connectivity_snapshot_applied ||
        !brightness_drag || !volume_muted || !volume_drag || !pair_drag) {
        ESP_LOGW(TAG, "touch smoke: short=%u root=%u scroll=%u detail=%u connectivity=%u brightness=%u muted=%u volume=%u pair=%u",
                 (unsigned)settings_short_retracted, (unsigned)settings_root_home, (unsigned)settings_scroll_stayed,
                 (unsigned)settings_detail_home, (unsigned)connectivity_snapshot_applied,
                 (unsigned)brightness_drag, (unsigned)volume_muted,
                 (unsigned)volume_drag, (unsigned)pair_drag);
        return false;
    }
    return true;
}

bool esp_bms_lvgl_ui_simulator_native_gesture_smoke(void)
{
    if (!UI_FLAG(INITIALIZED) || !s_native_gestures_supported ||
        s_touch_calibration_supported) {
        return false;
    }

    show_dashboard_view();
    if (!simulator_page_transition_smoke() || !simulator_navigation_page_smoke()) {
        return false;
    }
    move_to_page(ESP_BMS_LVGL_PAGE_BATTERY, false);
    const esp_bms_lvgl_page_t initial_page = s_ui.page;
    const uint32_t initial_flags = s_ui.flags;
    if (esp_bms_lvgl_ui_handle_native_gesture(
            ESP_BMS_LVGL_NATIVE_GESTURE_DOUBLE_TAP) != ESP_OK ||
        s_ui.page != initial_page || s_ui.flags != initial_flags) {
        return false;
    }

    const int32_t last_x = page_last_scroll_x();
    const esp_bms_lvgl_page_t next_page = page_from_scroll_x(clamp_i32(s_ui.width, 0, last_x));
    if (esp_bms_lvgl_ui_handle_native_gesture(
            ESP_BMS_LVGL_NATIVE_GESTURE_SWIPE_RIGHT) != ESP_OK ||
        s_ui.page != next_page ||
        esp_bms_lvgl_ui_handle_native_gesture(
            ESP_BMS_LVGL_NATIVE_GESTURE_SWIPE_LEFT) != ESP_OK ||
        s_ui.page != ESP_BMS_LVGL_PAGE_BATTERY) {
        return false;
    }

    if (esp_bms_lvgl_ui_handle_native_gesture(
            ESP_BMS_LVGL_NATIVE_GESTURE_SWIPE_DOWN) != ESP_OK ||
        !UI_FLAG(QUICK_PANEL_OPEN) ||
        esp_bms_lvgl_ui_handle_native_gesture(
            ESP_BMS_LVGL_NATIVE_GESTURE_KEY_NEXT) != ESP_OK ||
        native_focus_list().count == 0U ||
        esp_bms_lvgl_ui_handle_native_gesture(
            ESP_BMS_LVGL_NATIVE_GESTURE_SWIPE_UP) != ESP_OK ||
        UI_FLAG(QUICK_PANEL_OPEN)) {
        return false;
    }

    show_settings_view();
    if (dashboard_page_content_ready(ESP_BMS_LVGL_PAGE_BATTERY) ||
        dashboard_page_content_ready(ESP_BMS_LVGL_PAGE_GPS) ||
        dashboard_page_content_ready(ESP_BMS_LVGL_PAGE_CAST) ||
        dashboard_page_content_ready(ESP_BMS_LVGL_PAGE_MUSIC)) {
        return false;
    }
    lv_obj_t *theme_name = s_ui.settings_theme_name;
    if (!theme_name || !simulator_tree_has_label(s_ui.settings_carousel, ui_t("主题", "Theme")) ||
        lv_obj_has_flag(lv_obj_get_parent(theme_name), LV_OBJ_FLAG_CLICKABLE)) {
        return false;
    }
    const esp_bms_dashboard_snapshot_t saved = s_ui.last_snapshot;
    esp_bms_dashboard_snapshot_t themed = saved;
    const int32_t theme_names[][2] = { { 0x4e3b, 0x9898 }, { 0x9ed8, 0x8ba4 } };
    for (size_t index = 0; index < ARRAY_SIZE(theme_names); ++index) {
        lv_font_glyph_dsc_t descriptor;
        const lv_font_t *font = settings_title_font();
        if (!lv_font_get_glyph_dsc(font, &descriptor, (uint32_t)theme_names[index][0], 0) ||
            !lv_font_get_glyph_dsc(font, &descriptor, (uint32_t)theme_names[index][1], 0)) {
            return false;
        }
    }
    themed.instrument_theme.layout = ESP_BMS_INSTRUMENT_LAYOUT_DEFAULT;
    apply_dashboard_snapshot(&themed);
    const bool default_name = strcmp(lv_label_get_text(theme_name), ui_t("默认", "Default")) == 0;
    themed.instrument_theme.layout = ESP_BMS_INSTRUMENT_LAYOUT_ARC;
    snprintf(themed.instrument_theme.id, sizeof(themed.instrument_theme.id), "s1000rr");
    apply_dashboard_snapshot(&themed);
    const bool uploaded_name = strcmp(lv_label_get_text(theme_name), ui_t("宝马 S1000RR", "BMW S1000RR")) == 0;
    apply_dashboard_snapshot(&saved);
    if (!default_name || !uploaded_name) {
        return false;
    }
#if ESP_BMS_FEATURE_GPS || ESP_BMS_FEATURE_CONTROLLER
    settings_show_detail(SETTINGS_DETAIL_DASHBOARD);
    if (simulator_tree_has_label(s_ui.settings_detail, ui_t("仪表 UI", "Dashboard UI"))) {
        return false;
    }
#endif
    settings_show_detail(SETTINGS_DETAIL_SYSTEM);
    if (simulator_tree_has_label(s_ui.settings_detail, ui_t("屏幕校准", "Touch calibration")) ||
        simulator_tree_has_label(s_ui.settings_detail, ui_t("亮度", "Brightness")) ||
        simulator_tree_has_label(s_ui.settings_detail, ui_t("调节条位置", "Slider position")) ||
        simulator_tree_has_label(s_ui.settings_detail, ui_t("启动动画", "Boot animation")) ||
        simulator_tree_has_label(s_ui.settings_detail, ui_t("旋转屏幕", "Rotate screen"))) {
        return false;
    }
#if ESP_BMS_FEATURE_AUDIO
    if (esp_bms_lvgl_ui_handle_native_gesture(
            ESP_BMS_LVGL_NATIVE_GESTURE_KEY_NEXT) != ESP_OK ||
        esp_bms_lvgl_ui_handle_native_gesture(
            ESP_BMS_LVGL_NATIVE_GESTURE_KEY_CONFIRM) != ESP_OK ||
        s_ui.settings_system_view != (uint8_t)SETTINGS_SYSTEM_VIEW_VOLUME ||
        esp_bms_lvgl_ui_handle_native_gesture(
            ESP_BMS_LVGL_NATIVE_GESTURE_KEY_BACK) != ESP_OK ||
        s_ui.settings_system_view != (uint8_t)SETTINGS_SYSTEM_VIEW_ROOT) {
        return false;
    }
#endif

    show_dashboard_view();
    move_to_page(ESP_BMS_LVGL_PAGE_BATTERY, false);
    if (!(dashboard_page_content_ready(ESP_BMS_LVGL_PAGE_BATTERY) &&
          !dashboard_page_content_ready(ESP_BMS_LVGL_PAGE_GPS) &&
          !dashboard_page_content_ready(ESP_BMS_LVGL_PAGE_CAST) &&
          !dashboard_page_content_ready(ESP_BMS_LVGL_PAGE_MUSIC))) {
        return false;
    }
    /* After a page release/recreate the labels must be re-populated even when
     * the snapshot values did not change; otherwise the values disappear until
     * the next update (bms_label_set must not skip a label whose text pointer
     * does not yet point at the static buffer). */
    const bool soc_applied =
        s_ui.soc && lv_label_get_text(s_ui.soc) == s_ui.bms_soc_buf;
    const bool voltage_applied =
        s_ui.pack_voltage && lv_label_get_text(s_ui.pack_voltage) == s_ui.bms_pack_voltage_buf;
    return soc_applied && voltage_applied && simulator_quick_connectivity_smoke() &&
           simulator_settings_return_and_quick_levels_smoke();
}

bool esp_bms_lvgl_ui_simulator_gps_settings_visible(void)
{
    return UI_FLAG(INITIALIZED) && s_ui.settings_page &&
           !lv_obj_has_flag(s_ui.settings_page, LV_OBJ_FLAG_HIDDEN) &&
           s_ui.settings_detail_id == (uint8_t)SETTINGS_DETAIL_GPS;
}

esp_err_t esp_bms_lvgl_ui_simulator_open_gps_settings(void)
{
#if !ESP_BMS_FEATURE_GPS
    return ESP_ERR_INVALID_STATE;
#else
    ESP_RETURN_ON_FALSE(UI_FLAG(INITIALIZED), ESP_ERR_INVALID_STATE, TAG,
                        "UI is not initialized");
    show_settings_view();
    settings_show_detail(SETTINGS_DETAIL_GPS);
    ESP_RETURN_ON_FALSE(esp_bms_lvgl_ui_simulator_gps_settings_visible(),
                        ESP_ERR_INVALID_STATE, TAG, "GPS settings did not open");
    return ESP_OK;
#endif
}

bool esp_bms_lvgl_ui_simulator_gps_settings_smoke(void)
{
#if !ESP_BMS_FEATURE_GPS
    return false;
#else
    uint32_t gps_index = QUICK_PANEL_BUTTON_COUNT;
    for (uint32_t index = 0; index < QUICK_PANEL_BUTTON_COUNT; ++index) {
        if (QUICK_PANEL_ITEMS[index].kind == QUICK_ITEM_SPEED) {
            gps_index = index;
            break;
        }
    }
    if (gps_index >= QUICK_PANEL_BUTTON_COUNT || !s_ui.quick_panel_items[gps_index]) {
        return false;
    }
    set_quick_panel_open(true);
    if (lv_obj_send_event(s_ui.quick_panel_items[gps_index], LV_EVENT_CLICKED, NULL) != LV_RESULT_OK ||
        !esp_bms_lvgl_ui_simulator_gps_settings_visible()) {
        return false;
    }
    settings_show_detail(SETTINGS_DETAIL_DASHBOARD);
    settings_show_speed_unit_picker();
    settings_navigate_back();
    if (s_ui.settings_detail_id != (uint8_t)SETTINGS_DETAIL_DASHBOARD ||
        s_ui.settings_dashboard_view != (uint8_t)SETTINGS_DASHBOARD_VIEW_ROOT) {
        return false;
    }
#if ESP_BMS_FEATURE_CONTROLLER
    settings_show_speed_source_picker();
    settings_navigate_back();
    if (s_ui.settings_detail_id != (uint8_t)SETTINGS_DETAIL_DASHBOARD ||
        s_ui.settings_dashboard_view != (uint8_t)SETTINGS_DASHBOARD_VIEW_ROOT) {
        return false;
    }
#endif
    settings_show_detail(SETTINGS_DETAIL_GPS);
    return true;
#endif
}

bool esp_bms_lvgl_ui_simulator_settings_scroll_smoke(void)
{
    if (!UI_FLAG(INITIALIZED) || !s_ui.settings_carousel) {
        return false;
    }
    show_settings_view();
    lv_obj_update_layout(s_ui.settings_carousel);
    const int32_t bottom = lv_obj_get_scroll_bottom(s_ui.settings_carousel);
    lv_obj_scroll_by(s_ui.settings_carousel, 0, bottom, LV_ANIM_OFF);
    bool scrolled = bottom == 0 || lv_obj_get_scroll_y(s_ui.settings_carousel) < 0;
    lv_obj_scroll_to_y(s_ui.settings_carousel, 0, LV_ANIM_OFF);
#if ESP_BMS_FEATURE_GPS
    settings_show_detail(SETTINGS_DETAIL_GPS);
    lv_obj_update_layout(s_ui.settings_detail);
    const int32_t gps_bottom = lv_obj_get_scroll_bottom(s_ui.settings_detail);
    lv_obj_scroll_by(s_ui.settings_detail, 0, gps_bottom, LV_ANIM_OFF);
    scrolled = scrolled && (gps_bottom == 0 || lv_obj_get_scroll_y(s_ui.settings_detail) < 0);
    lv_obj_scroll_to_y(s_ui.settings_detail, 0, LV_ANIM_OFF);
#endif
#if ESP_BMS_FEATURE_BMS
    settings_show_detail(SETTINGS_DETAIL_BMS);
    s_ui.last_snapshot.bms_scan_candidate_count = 0U;
    memset(s_ui.last_snapshot.bms_scan_candidates,
           0,
           sizeof(s_ui.last_snapshot.bms_scan_candidates));
    settings_show_bms_ble_popup(SETTINGS_BLE_SOURCE_BMS, false);
    const uint32_t empty_bms_candidate_list_objects = esp_bms_lvgl_ui_simulator_object_count();
    lv_obj_t *const initial_bms_ble_status = s_ui.settings_bms_ble_status;
    lv_obj_t *const initial_bms_ble_list = s_ui.settings_bms_ble_list;
    s_ui.last_snapshot.bms_scan_candidate_count = 6U;
    for (uint8_t index = 0; index < 6U; ++index) {
        esp_bms_bms_scan_candidate_t *candidate = &s_ui.last_snapshot.bms_scan_candidates[index];
        (void)snprintf(candidate->mac,
                       sizeof(candidate->mac),
                       "00:11:22:33:44:%02X",
                       (unsigned)index);
        (void)snprintf(candidate->name, sizeof(candidate->name), "BMS %u", (unsigned)index + 1U);
        candidate->rssi = (int8_t)(-45 - (int8_t)index);
        candidate->has_name = true;
    }
    (void)snprintf(s_ui.last_snapshot.bms_scan_candidates[0].name,
                   sizeof(s_ui.last_snapshot.bms_scan_candidates[0].name),
                   "midea");
    (void)snprintf(s_ui.last_snapshot.bms_scan_candidates[1].name,
                   sizeof(s_ui.last_snapshot.bms_scan_candidates[1].name),
                   "Other BMS");
    (void)snprintf(s_ui.last_snapshot.bms_scan_candidates[2].name,
                   sizeof(s_ui.last_snapshot.bms_scan_candidates[2].name),
                   "midea");
    s_ui.last_snapshot.bms_scan_candidates[3].name[0] = '\0';
    s_ui.last_snapshot.bms_scan_candidates[3].has_name = false;
    settings_bms_ble_refresh_rows(&s_ui.last_snapshot,
                                  SETTINGS_BLE_SOURCE_BMS,
                                  false,
                                  "simulator-six");
    const char *bms_list_text = lv_label_get_text(s_ui.settings_bms_ble_list);
    const bool bms_six_direct = strstr(bms_list_text, "midea 44:00 -45 dBm") != NULL &&
                                strstr(bms_list_text, "Other BMS 44:01 -46 dBm") != NULL &&
                                strstr(bms_list_text, "midea 44:02 -47 dBm") != NULL &&
                                strstr(bms_list_text, "设备 44:03 -48 dBm") != NULL &&
                                strstr(bms_list_text, "BMS 6 44:05 -50 dBm") != NULL &&
                                strstr(bms_list_text, "More devices") == NULL;

    s_ui.last_snapshot.bms_scan_candidate_count = 7U;
    esp_bms_bms_scan_candidate_t *candidate = &s_ui.last_snapshot.bms_scan_candidates[6];
    (void)snprintf(candidate->mac, sizeof(candidate->mac), "00:11:22:33:44:06");
    (void)snprintf(candidate->name, sizeof(candidate->name), "BMS 7");
    candidate->rssi = -51;
    candidate->has_name = true;
    settings_bms_ble_refresh_rows(&s_ui.last_snapshot,
                                  SETTINGS_BLE_SOURCE_BMS,
                                  false,
                                  "simulator-seven-first");
    bms_list_text = lv_label_get_text(s_ui.settings_bms_ble_list);
    bool more_action = false;
    const bool bms_seven_first = strstr(bms_list_text, "More devices") != NULL &&
                                 strstr(bms_list_text, "BMS 6") == NULL &&
                                 settings_bms_ble_candidate_index(7U, false, 5U, &more_action) ==
                                     UINT8_MAX &&
                                 more_action;
    const int32_t bms_row_stride =
        (s_ui.width < s_ui.height ? SETTINGS_CHOICE_ROW_H_PORTRAIT :
                                    SETTINGS_CHOICE_ROW_H_LANDSCAPE) +
        (s_ui.width < s_ui.height ? 7 : 5);
    s_ui.settings_bms_confirm_mac[0] = '\0';
    const bool bms_more_clicked =
        settings_bms_ble_simulator_activate_relative_y(5 * bms_row_stride) &&
        s_ui.settings_ble_more_page && !s_ui.settings_bms_popup &&
        s_ui.settings_bms_confirm_mac[0] == '\0';
    bms_list_text = lv_label_get_text(s_ui.settings_bms_ble_list);
    const bool bms_seven_more = strstr(bms_list_text, "BMS 6") != NULL &&
                                strstr(bms_list_text, "BMS 7") != NULL &&
                                strstr(bms_list_text, "More devices") == NULL &&
                                settings_bms_ble_candidate_index(7U, true, 0U, NULL) == 5U &&
                                bms_more_clicked;

    s_ui.last_snapshot.bms_scan_candidate_count = ESP_BMS_BMS_SCAN_MAX_CANDIDATES;
    for (uint8_t index = 7U; index < ESP_BMS_BMS_SCAN_MAX_CANDIDATES; ++index) {
        candidate = &s_ui.last_snapshot.bms_scan_candidates[index];
        (void)snprintf(candidate->mac,
                       sizeof(candidate->mac),
                       "00:11:22:33:44:%02X",
                       (unsigned)index);
        (void)snprintf(candidate->name, sizeof(candidate->name), "BMS %u", (unsigned)index + 1U);
        candidate->rssi = (int8_t)(-45 - (int8_t)index);
        candidate->has_name = true;
    }
    candidate = &s_ui.last_snapshot.bms_scan_candidates[11];
    candidate->name[0] = '\0';
    candidate->has_name = false;
    s_ui.settings_ble_more_page = false;
    settings_bms_ble_refresh_rows(&s_ui.last_snapshot,
                                  SETTINGS_BLE_SOURCE_BMS,
                                  false,
                                  "simulator-twelve-first");
    const bool bms_twelve_first =
        strstr(lv_label_get_text(s_ui.settings_bms_ble_list), "More devices") != NULL &&
        settings_bms_ble_candidate_index(12U, false, 6U, NULL) == UINT8_MAX;
    s_ui.settings_ble_more_page = true;
    settings_bms_ble_refresh_rows(&s_ui.last_snapshot,
                                  SETTINGS_BLE_SOURCE_BMS,
                                  false,
                                  "simulator-twelve-more");
    bms_list_text = lv_label_get_text(s_ui.settings_bms_ble_list);
    const bool bms_candidate_list_compact =
        esp_bms_lvgl_ui_simulator_object_count() == empty_bms_candidate_list_objects &&
        s_ui.settings_bms_ble_status == initial_bms_ble_status &&
        s_ui.settings_bms_ble_list == initial_bms_ble_list &&
        !lv_obj_has_flag(s_ui.settings_bms_ble_list, LV_OBJ_FLAG_HIDDEN) &&
        strstr(bms_list_text, "BMS 6 44:05") != NULL &&
        strstr(bms_list_text, "设备 44:0B") != NULL &&
        settings_bms_ble_candidate_index(12U, true, 6U, NULL) == 11U;
    settings_navigate_back();
    const bool bms_more_back_returns_first =
        !s_ui.settings_ble_more_page &&
        s_ui.settings_bms_view == (uint8_t)SETTINGS_BMS_VIEW_BLE_LIST &&
        s_ui.pending_event.action == ESP_BMS_LVGL_ACTION_NONE &&
        strstr(lv_label_get_text(s_ui.settings_bms_ble_list), "More devices") != NULL;
    settings_navigate_back();
    const bool bms_back_cancels_scan =
        s_ui.settings_bms_view == (uint8_t)SETTINGS_BMS_VIEW_ROOT &&
        s_ui.pending_event.action == ESP_BMS_LVGL_ACTION_CANCEL_BMS_CONNECTION;
    memset(&s_ui.pending_event, 0, sizeof(s_ui.pending_event));
    settings_show_bms_ble_popup(SETTINGS_BLE_SOURCE_BMS, false);
    candidate = &s_ui.last_snapshot.bms_scan_candidates[0];
    (void)snprintf(candidate->mac, sizeof(candidate->mac), "00:11:22:33:44:55");
    settings_show_bms_bind_confirm(candidate);
    native_gesture_back();
    const bool bms_confirm_back_cancels_scan =
        !s_ui.settings_bms_popup &&
        s_ui.pending_event.action == ESP_BMS_LVGL_ACTION_CANCEL_BMS_CONNECTION;
    memset(&s_ui.pending_event, 0, sizeof(s_ui.pending_event));
    settings_show_bms_ble_popup(SETTINGS_BLE_SOURCE_BMS, false);
    s_ui.settings_ble_more_page = true;
    settings_bms_ble_refresh_rows(&s_ui.last_snapshot,
                                  SETTINGS_BLE_SOURCE_BMS,
                                  false,
                                  "simulator-bms-more-click");
    s_ui.settings_bms_confirm_mac[0] = '\0';
    s_ui.settings_bms_confirm_name[0] = '\0';
    const bool bms_more_candidate_clicked =
        settings_bms_ble_simulator_activate_relative_y(6 * bms_row_stride) &&
        s_ui.settings_bms_popup &&
        strcmp(s_ui.settings_bms_confirm_mac, "00:11:22:33:44:0B") == 0 &&
        strcmp(s_ui.settings_bms_confirm_name, "设备") == 0;
    settings_bms_popup_close();
#else
    const bool bms_back_cancels_scan = true;
    const bool bms_confirm_back_cancels_scan = true;
    const bool bms_candidate_list_compact = true;
    const bool bms_more_back_returns_first = true;
    const bool bms_six_direct = true;
    const bool bms_seven_first = true;
    const bool bms_seven_more = true;
    const bool bms_twelve_first = true;
    const bool bms_more_candidate_clicked = true;
#endif
#if ESP_BMS_FEATURE_CONTROLLER
    settings_show_detail(SETTINGS_DETAIL_CONTROLLER);
    s_ui.last_snapshot.controller_scan_candidate_count = 0U;
    memset(s_ui.last_snapshot.controller_scan_candidates,
           0,
           sizeof(s_ui.last_snapshot.controller_scan_candidates));
    settings_show_bms_ble_popup(SETTINGS_BLE_SOURCE_CONTROLLER, false);
    const bool controller_zero_empty =
        lv_obj_has_flag(s_ui.settings_bms_ble_list, LV_OBJ_FLAG_HIDDEN);
    s_ui.last_snapshot.controller_scan_candidate_count = 6U;
    for (uint8_t index = 0U; index < ESP_BMS_BMS_SCAN_MAX_CANDIDATES; ++index) {
        esp_bms_bms_scan_candidate_t *candidate =
            &s_ui.last_snapshot.controller_scan_candidates[index];
        (void)snprintf(candidate->mac,
                       sizeof(candidate->mac),
                       "10:11:22:33:44:%02X",
                       (unsigned)index);
        (void)snprintf(candidate->name, sizeof(candidate->name), "CTL %u", (unsigned)index + 1U);
        candidate->rssi = (int8_t)(-55 - (int8_t)index);
        candidate->has_name = true;
    }
    settings_bms_ble_refresh_rows(&s_ui.last_snapshot,
                                  SETTINGS_BLE_SOURCE_CONTROLLER,
                                  false,
                                  "simulator-controller-six");
    const bool controller_six_direct =
        strstr(lv_label_get_text(s_ui.settings_bms_ble_list), "CTL 6") != NULL &&
        strstr(lv_label_get_text(s_ui.settings_bms_ble_list), "More devices") == NULL;
    s_ui.last_snapshot.controller_scan_candidate_count = 7U;
    settings_bms_ble_refresh_rows(&s_ui.last_snapshot,
                                  SETTINGS_BLE_SOURCE_CONTROLLER,
                                  false,
                                  "simulator-controller-seven");
    const bool controller_seven_first =
        strstr(lv_label_get_text(s_ui.settings_bms_ble_list), "More devices") != NULL &&
        strstr(lv_label_get_text(s_ui.settings_bms_ble_list), "CTL 6") == NULL;
    s_ui.last_snapshot.controller_scan_candidate_count = ESP_BMS_BMS_SCAN_MAX_CANDIDATES;
    s_ui.last_snapshot.controller_scan_candidates[11].name[0] = '\0';
    s_ui.last_snapshot.controller_scan_candidates[11].has_name = false;
    s_ui.settings_ble_more_page = true;
    settings_bms_ble_refresh_rows(&s_ui.last_snapshot,
                                  SETTINGS_BLE_SOURCE_CONTROLLER,
                                  false,
                                  "simulator-controller-twelve-more");
    const char *controller_list_text = lv_label_get_text(s_ui.settings_bms_ble_list);
    const bool controller_twelve_more = strstr(controller_list_text, "CTL 6") != NULL &&
                                        strstr(controller_list_text, "设备 44:0B") != NULL &&
                                        strcmp(s_ui.last_snapshot.controller_scan_candidates[
                                                   settings_bms_ble_candidate_index(
                                                       12U, true, 0U, NULL)]
                                                   .mac,
                                               "10:11:22:33:44:05") == 0;
    settings_navigate_back();
    const bool controller_more_back_returns_first =
        !s_ui.settings_ble_more_page &&
        s_ui.settings_controller_view == (uint8_t)SETTINGS_CONTROLLER_VIEW_BLE_LIST &&
        strstr(lv_label_get_text(s_ui.settings_bms_ble_list), "More devices") != NULL;
    settings_navigate_back();
    const bool controller_back_returns_root =
        s_ui.settings_controller_view == (uint8_t)SETTINGS_CONTROLLER_VIEW_ROOT;
    settings_show_bms_ble_popup(SETTINGS_BLE_SOURCE_CONTROLLER, false);
    s_ui.settings_ble_more_page = true;
    settings_bms_ble_refresh_rows(&s_ui.last_snapshot,
                                  SETTINGS_BLE_SOURCE_CONTROLLER,
                                  false,
                                  "simulator-controller-more-click");
    s_ui.settings_bms_confirm_mac[0] = '\0';
    s_ui.settings_bms_confirm_name[0] = '\0';
    const bool controller_more_candidate_clicked =
        settings_bms_ble_simulator_activate_relative_y(0) && s_ui.settings_bms_popup &&
        strcmp(s_ui.settings_bms_confirm_mac, "10:11:22:33:44:05") == 0 &&
        strcmp(s_ui.settings_bms_confirm_name, "CTL 6") == 0;
    settings_bms_popup_close();
#else
    const bool controller_zero_empty = true;
    const bool controller_six_direct = true;
    const bool controller_seven_first = true;
    const bool controller_twelve_more = true;
    const bool controller_more_back_returns_first = true;
    const bool controller_back_returns_root = true;
    const bool controller_more_candidate_clicked = true;
#endif
    esp_bms_dashboard_snapshot_t bluetooth_snapshot = s_ui.last_snapshot;
    const bool previous_language_zh = ui_language_zh();
    ui_language_set_zh(false);
    bluetooth_snapshot.bluetooth_advertise_pending = false;
    bluetooth_snapshot.bluetooth_pairing = false;
    esp_bms_dashboard_snapshot_flag_set(&bluetooth_snapshot, ESP_BMS_DASHBOARD_FLAG_BLUETOOTH_ADVERTISING, false);
    esp_bms_dashboard_snapshot_flag_set(&bluetooth_snapshot, ESP_BMS_DASHBOARD_FLAG_BLUETOOTH_CONNECTED, false);
    bluetooth_snapshot.bms_error_text[0] = '\0';
    apply_dashboard_snapshot(&bluetooth_snapshot);
    settings_show_detail(SETTINGS_DETAIL_BLUETOOTH);
    const bool bluetooth_default_hides_pin =
        s_ui.settings_detail_id == (uint8_t)SETTINGS_DETAIL_BLUETOOTH &&
        !simulator_tree_has_label(s_ui.settings_detail, "PIN 123456") &&
        simulator_tree_has_label(s_ui.settings_detail, "Not connected") &&
        simulator_tree_has_label(s_ui.settings_detail, "Hidden");
    bluetooth_snapshot.bluetooth_advertise_pending = true;
    apply_dashboard_snapshot(&bluetooth_snapshot);
    const bool bluetooth_starting = simulator_tree_has_label(s_ui.settings_detail, "Starting") &&
        simulator_tree_has_label(s_ui.settings_detail, "Not connected") &&
        !simulator_tree_has_label(s_ui.settings_detail, "Discoverable");
    bluetooth_snapshot.bluetooth_advertise_pending = false;
    esp_bms_dashboard_snapshot_flag_set(&bluetooth_snapshot, ESP_BMS_DASHBOARD_FLAG_BLUETOOTH_ADVERTISING, true);
    apply_dashboard_snapshot(&bluetooth_snapshot);
    const bool bluetooth_discoverable = simulator_tree_has_label(s_ui.settings_detail, "Discoverable") &&
        simulator_tree_has_label(s_ui.settings_detail, "Not connected") &&
        settings_detail_action_switch_on(ESP_BMS_LVGL_ACTION_ENABLE_BLUETOOTH_ADVERTISING);
    esp_bms_dashboard_snapshot_flag_set(&bluetooth_snapshot, ESP_BMS_DASHBOARD_FLAG_BLUETOOTH_ADVERTISING, false);
    bluetooth_snapshot.bluetooth_pairing = true;
    apply_dashboard_snapshot(&bluetooth_snapshot);
    const bool bluetooth_pairing = simulator_tree_has_label(s_ui.settings_detail, "Pairing") &&
        simulator_tree_has_label(s_ui.settings_detail, "Hidden");
    (void)snprintf(bluetooth_snapshot.bms_error_text,
                   sizeof(bluetooth_snapshot.bms_error_text),
                   "PIN 123456");
    apply_dashboard_snapshot(&bluetooth_snapshot);
    const bool bluetooth_pin_visible =
        s_ui.settings_detail_id == (uint8_t)SETTINGS_DETAIL_BLUETOOTH &&
        simulator_tree_has_label(s_ui.settings_detail, "PIN 123456");
    bluetooth_snapshot.bms_error_text[0] = '\0';
    apply_dashboard_snapshot(&bluetooth_snapshot);
    const bool bluetooth_pin_hidden =
        s_ui.settings_detail_id == (uint8_t)SETTINGS_DETAIL_BLUETOOTH &&
        !simulator_tree_has_label(s_ui.settings_detail, "PIN 123456");
    bluetooth_snapshot.bluetooth_pairing = false;
    esp_bms_dashboard_snapshot_flag_set(&bluetooth_snapshot, ESP_BMS_DASHBOARD_FLAG_BLUETOOTH_CONNECTED, true);
    apply_dashboard_snapshot(&bluetooth_snapshot);
    const bool bluetooth_connected = simulator_tree_has_label(s_ui.settings_detail, "Connected") &&
        simulator_tree_has_label(s_ui.settings_detail, "Hidden") &&
        !settings_detail_action_switch_on(ESP_BMS_LVGL_ACTION_ENABLE_BLUETOOTH_ADVERTISING);
    ui_language_set_zh(true);
    esp_bms_dashboard_snapshot_flag_set(&bluetooth_snapshot, ESP_BMS_DASHBOARD_FLAG_BLUETOOTH_CONNECTED, false);
    apply_dashboard_snapshot(&bluetooth_snapshot);
    const bool bluetooth_disconnected = simulator_tree_has_label(s_ui.settings_detail, "未连接") &&
        simulator_tree_has_label(s_ui.settings_detail, "附近不可见");
    show_dashboard_view();
    ui_language_set_zh(previous_language_zh);
    return scrolled && bms_six_direct && bms_seven_first && bms_seven_more &&
           bms_twelve_first && bms_candidate_list_compact && bms_more_back_returns_first &&
           bms_more_candidate_clicked && bms_back_cancels_scan &&
           bms_confirm_back_cancels_scan && controller_zero_empty &&
           controller_six_direct && controller_seven_first && controller_twelve_more &&
           controller_more_candidate_clicked && controller_more_back_returns_first &&
           controller_back_returns_root &&
           bluetooth_default_hides_pin &&
           bluetooth_starting && bluetooth_discoverable && bluetooth_pairing &&
           bluetooth_pin_visible && bluetooth_pin_hidden && bluetooth_connected && bluetooth_disconnected;
}

#endif

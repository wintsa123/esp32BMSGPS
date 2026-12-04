/*
 * UI 模块: speed
 * 由 ui_split.py 从 esp_bms_lvgl_ui.c 拆分生成（按功能模块）。
 */
#include "esp_bms_lvgl_ui_internal.h"

void gps_label_set(lv_obj_t *label_obj,
                          char *buffer,
                          size_t buffer_len,
                          const char *text)
{
    if (!label_obj) {
        return;
    }
    /* Skip only if the label already points at the buffer and the text is
     * unchanged; after a page release/recreate the label holds the LVGL
     * default placeholder text while the buffer still holds the old value. */
    if (lv_label_get_text(label_obj) == buffer && strcmp(buffer, text) == 0) {
        return;
    }
    snprintf(buffer, buffer_len, "%s", text);
    lv_label_set_text_static(label_obj, buffer);
}

void speed_page_sync(const esp_bms_dashboard_snapshot_t *snapshot)
{
    if (!snapshot || !s_ui.gps_page) {
        return;
    }

    const bool renderable = ESP_BMS_FEATURE_GPS || ESP_BMS_FEATURE_CONTROLLER;
    const bool changed = s_ui.speed_page_renderable != renderable;
    esp_bms_lvgl_page_t retained_page = s_ui.page;

    s_ui.speed_page_renderable = renderable;
    if (!renderable &&
        (retained_page == ESP_BMS_LVGL_PAGE_CONTROLLER ||
         retained_page == ESP_BMS_LVGL_PAGE_GPS)) {
        retained_page = ESP_BMS_LVGL_PAGE_BATTERY;
    }

    if (changed && s_ui.pages) {
        lv_obj_set_x(s_ui.gps_page, page_target_scroll_x(ESP_BMS_LVGL_PAGE_GPS));
        if (s_ui.cast_page) {
            lv_obj_set_x(s_ui.cast_page, page_target_scroll_x(ESP_BMS_LVGL_PAGE_CAST));
        }
        if (s_ui.music_page) {
            lv_obj_set_x(s_ui.music_page, page_target_scroll_x(ESP_BMS_LVGL_PAGE_MUSIC));
        }
        if (s_ui.page_transition_gps) {
            lv_obj_set_x(s_ui.page_transition_gps,
                         page_target_scroll_x(ESP_BMS_LVGL_PAGE_GPS));
        }
        if (s_ui.page_transition_cast) {
            lv_obj_set_x(s_ui.page_transition_cast,
                         page_target_scroll_x(ESP_BMS_LVGL_PAGE_CAST));
        }
        if (s_ui.page_transition_music) {
            lv_obj_set_x(s_ui.page_transition_music,
                         page_target_scroll_x(ESP_BMS_LVGL_PAGE_MUSIC));
        }
        const int32_t navigation_x = page_target_scroll_x(ESP_BMS_LVGL_PAGE_NAVIGATION);
        lv_obj_set_x(s_ui.navigation_page, navigation_x);
        lv_obj_set_x(s_ui.page_transition_navigation, navigation_x);
        move_to_page(retained_page, false);
        lv_obj_invalidate(s_ui.pages);
    }
}

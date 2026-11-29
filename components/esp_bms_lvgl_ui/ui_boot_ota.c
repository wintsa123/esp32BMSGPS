/*
 * UI 模块: boot_ota
 * 由 ui_split.py 从 esp_bms_lvgl_ui.c 拆分生成（按功能模块）。
 */
#include "esp_bms_lvgl_ui_internal.h"
static lv_obj_t *boot_line(lv_obj_t *parent,
                           int32_t x,
                           int32_t y,
                           int32_t w,
                           int32_t h,
                           lv_color_t color,
                           lv_opa_t opacity)
{
    lv_obj_t *line = lv_obj_create(parent);
    clear_style(line);
    lv_obj_set_pos(line, x, y);
    lv_obj_set_size(line, w, h);
    lv_obj_set_style_bg_color(line, color, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(line, opacity, LV_PART_MAIN);
    lv_obj_clear_flag(line, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    return line;
}

static void boot_overlay_delete(void)
{
    if (s_ui.boot_overlay) {
        lv_obj_delete(s_ui.boot_overlay);
    }
    s_ui.boot_overlay = NULL;
    s_ui.boot_status = NULL;
    s_ui.boot_progress = NULL;
    s_ui.boot_scan_line = NULL;
    s_ui.boot_instrument.object = NULL;
    memset(s_ui.boot_charge_segments, 0, sizeof(s_ui.boot_charge_segments));
}

static lv_obj_t *boot_overlay_create(bool opaque)
{
    boot_overlay_delete();
    lv_obj_t *overlay = lv_obj_create(s_ui.root);
    clear_style(overlay);
    lv_obj_set_pos(overlay, 0, 0);
    lv_obj_set_size(overlay, s_ui.width, s_ui.height);
    lv_obj_set_style_bg_color(overlay, COLOR_DASHBOARD_BG, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(overlay, opaque ? LV_OPA_COVER : LV_OPA_TRANSP,
                            LV_PART_MAIN);
    lv_obj_add_flag(overlay, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_FLOATING);
    lv_obj_clear_flag(overlay, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_move_foreground(overlay);
    s_ui.boot_overlay = overlay;
    return overlay;
}

static void boot_corner_marks(lv_obj_t *parent)
{
    const int32_t margin = 10;
    const int32_t length = 22;
    const int32_t bottom = s_ui.height - margin - 2;
    const int32_t right = s_ui.width - margin - 2;

    (void)boot_line(parent, margin, margin, length, 2, COLOR_BOOT_CYAN, LV_OPA_COVER);
    (void)boot_line(parent, margin, margin, 2, length, COLOR_BOOT_CYAN, LV_OPA_COVER);
    (void)boot_line(parent, right - length, margin, length, 2,
                    COLOR_BOOT_CYAN, LV_OPA_COVER);
    (void)boot_line(parent, right, margin, 2, length, COLOR_BOOT_CYAN, LV_OPA_COVER);
    (void)boot_line(parent, margin, bottom, length, 2, COLOR_BOOT_CYAN, LV_OPA_COVER);
    (void)boot_line(parent, margin, bottom - length, 2, length,
                    COLOR_BOOT_CYAN, LV_OPA_COVER);
    (void)boot_line(parent, right - length, bottom, length, 2,
                    COLOR_BOOT_CYAN, LV_OPA_COVER);
    (void)boot_line(parent, right, bottom - length, 2, length,
                    COLOR_BOOT_CYAN, LV_OPA_COVER);
}

static void boot_charge_create(void)
{
    const bool portrait = s_ui.width < s_ui.height;
    lv_obj_t *overlay = boot_overlay_create(true);

    for (int32_t x = 32; x < s_ui.width; x += 32) {
        (void)boot_line(overlay, x, 28, 1, s_ui.height - 56,
                        COLOR_BOOT_GRID, LV_OPA_COVER);
    }
    for (int32_t y = 40; y < s_ui.height - 24; y += 28) {
        (void)boot_line(overlay, 16, y, s_ui.width - 32, 1,
                        COLOR_BOOT_GRID, LV_OPA_COVER);
    }
    boot_corner_marks(overlay);

    lv_obj_t *system_title = label(overlay,
                                   18,
                                   12,
                                   s_ui.width - 36,
                                   18,
                                   &lv_font_montserrat_14);
    lv_label_set_text(system_title, "POWER CORE // BOOT");
    lv_obj_set_style_text_color(system_title, COLOR_BOOT_CYAN, LV_PART_MAIN);
    lv_obj_set_style_text_letter_space(system_title, 1, LV_PART_MAIN);

    const int32_t frame_w = portrait ? s_ui.width - 56 : s_ui.width - 104;
    const int32_t frame_h = portrait ? 64 : 58;
    const int32_t frame_x = (s_ui.width - frame_w) / 2 - 3;
    const int32_t frame_y = portrait ? 108 : 72;
    lv_obj_t *battery = lv_obj_create(overlay);
    clear_style(battery);
    lv_obj_set_pos(battery, frame_x, frame_y);
    lv_obj_set_size(battery, frame_w, frame_h);
    lv_obj_set_style_bg_color(battery, COLOR_DASHBOARD_BG, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(battery, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_width(battery, 2, LV_PART_MAIN);
    lv_obj_set_style_border_color(battery, COLOR_BOOT_CYAN, LV_PART_MAIN);
    lv_obj_set_style_border_opa(battery, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_radius(battery, 4, LV_PART_MAIN);
    lv_obj_clear_flag(battery, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    (void)boot_line(overlay,
                    frame_x + frame_w + 4,
                    frame_y + (frame_h - 20) / 2,
                    7,
                    20,
                    COLOR_BOOT_CYAN,
                    LV_OPA_COVER);

    const int32_t gap = 3;
    const int32_t inner_w = frame_w - 16;
    const int32_t segment_w =
        (inner_w - ((int32_t)BOOT_CHARGE_SEGMENT_COUNT - 1) * gap) /
        (int32_t)BOOT_CHARGE_SEGMENT_COUNT;
    for (uint32_t index = 0U; index < BOOT_CHARGE_SEGMENT_COUNT; ++index) {
        lv_obj_t *segment = lv_obj_create(battery);
        clear_style(segment);
        lv_obj_set_pos(segment,
                       6 + (int32_t)index * (segment_w + gap),
                       7);
        lv_obj_set_size(segment, segment_w, frame_h - 18);
        lv_obj_set_style_bg_color(segment, COLOR_BOOT_DIM, LV_PART_MAIN);
        lv_obj_set_style_bg_opa(segment, LV_OPA_COVER, LV_PART_MAIN);
        lv_obj_set_style_border_width(segment, 1, LV_PART_MAIN);
        lv_obj_set_style_border_color(segment, COLOR_BOOT_BLUE, LV_PART_MAIN);
        lv_obj_set_style_border_opa(segment, LV_OPA_60, LV_PART_MAIN);
        lv_obj_set_style_radius(segment, 2, LV_PART_MAIN);
        lv_obj_clear_flag(segment, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
        s_ui.boot_charge_segments[index] = segment;
    }

    s_ui.boot_progress = label(overlay,
                               0,
                               frame_y + frame_h + (portrait ? 22 : 14),
                               s_ui.width,
                               lv_font_montserrat_48.line_height + 4,
                               &lv_font_montserrat_48);
    snprintf(s_ui.boot_progress_buf, sizeof(s_ui.boot_progress_buf), "0%%");
    lv_label_set_text_static(s_ui.boot_progress, s_ui.boot_progress_buf);
    lv_obj_set_style_text_align(s_ui.boot_progress, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
    lv_obj_set_style_text_color(s_ui.boot_progress, COLOR_BOOT_CYAN, LV_PART_MAIN);

    s_ui.boot_status = label(overlay,
                             20,
                             s_ui.height - 48,
                             s_ui.width - 40,
                             24,
                             &lv_font_montserrat_14);
    snprintf(s_ui.boot_status_buf, sizeof(s_ui.boot_status_buf), "POWER ON");
    lv_label_set_text_static(s_ui.boot_status, s_ui.boot_status_buf);
    lv_obj_set_style_text_align(s_ui.boot_status, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
    lv_obj_set_style_text_color(s_ui.boot_status, COLOR_TEXT, LV_PART_MAIN);
    lv_obj_set_style_text_letter_space(s_ui.boot_status, 2, LV_PART_MAIN);

    s_ui.boot_scan_line = boot_line(overlay,
                                    14,
                                    32,
                                    s_ui.width - 28,
                                    2,
                                    COLOR_BOOT_CYAN,
                                    LV_OPA_50);
    lv_obj_move_foreground(s_ui.boot_scan_line);
}

esp_err_t esp_bms_lvgl_ui_boot_start(const esp_bms_dashboard_snapshot_t *snapshot)
{
    ESP_RETURN_ON_FALSE(snapshot, ESP_ERR_INVALID_ARG, TAG, "snapshot is required");
    ESP_RETURN_ON_FALSE(UI_FLAG(INITIALIZED), ESP_ERR_INVALID_STATE, TAG,
                        "UI is not initialized");
    ESP_RETURN_ON_ERROR(rebuild_screen_if_needed(snapshot), TAG,
                        "rebuild boot UI failed");

    if (snapshot->language_zh != ui_language_zh()) {
        ui_language_set_zh(snapshot->language_zh);
        ESP_RETURN_ON_ERROR(ui_rebuild_screen(snapshot, true), TAG,
                            "rebuild boot UI for language failed");
    }
    s_ui.boot_speed_unit = snapshot->speed_unit;
    s_ui.boot_active = true;
    apply_dashboard_snapshot(snapshot);
    show_dashboard_view();
    move_to_page(ESP_BMS_LVGL_PAGE_BATTERY, false);

    if (instrument_theme_available(&snapshot->instrument_theme)) {
        instrument_view_create(&s_ui.boot_instrument, boot_overlay_create(true));
        instrument_view_sweep(&s_ui.boot_instrument, &snapshot->instrument_theme,
                              s_ui.boot_speed_unit, 0U);
    } else {
        boot_charge_create();
    }
    return esp_bms_lvgl_ui_boot_update(0U, "POWER ON");
}

esp_err_t esp_bms_lvgl_ui_boot_update(uint8_t progress_percent, const char *status_text)
{
    ESP_RETURN_ON_FALSE(UI_FLAG(INITIALIZED), ESP_ERR_INVALID_STATE, TAG,
                        "UI is not initialized");
    ESP_RETURN_ON_FALSE(s_ui.boot_active && s_ui.boot_overlay,
                        ESP_ERR_INVALID_STATE, TAG, "boot animation is not active");

    const uint8_t progress = progress_percent > 100U ? 100U : progress_percent;
    if (s_ui.boot_instrument.object) {
        instrument_view_sweep(&s_ui.boot_instrument, &s_ui.boot_instrument.theme,
                              s_ui.boot_speed_unit, progress);
    } else {
        char progress_text[sizeof(s_ui.boot_progress_buf)] = { 0 };
        (void)snprintf(progress_text, sizeof(progress_text), "%u%%", (unsigned)progress);
        gps_label_set(s_ui.boot_progress,
                      s_ui.boot_progress_buf,
                      sizeof(s_ui.boot_progress_buf),
                      progress_text);
        gps_label_set(s_ui.boot_status,
                      s_ui.boot_status_buf,
                      sizeof(s_ui.boot_status_buf),
                      status_text && status_text[0] != '\0' ? status_text : "BOOT");
        const uint32_t filled = progress == 0U
                                    ? 0U
                                    : (((uint32_t)progress * BOOT_CHARGE_SEGMENT_COUNT) + 99U) /
                                          100U;
        for (uint32_t index = 0U; index < BOOT_CHARGE_SEGMENT_COUNT; ++index) {
            if (!s_ui.boot_charge_segments[index]) {
                continue;
            }
            const bool active = index < filled;
            lv_obj_set_style_bg_color(s_ui.boot_charge_segments[index],
                                      active ? COLOR_BOOT_CYAN : COLOR_BOOT_DIM,
                                      LV_PART_MAIN);
            lv_obj_set_style_border_color(s_ui.boot_charge_segments[index],
                                          active ? COLOR_BOOT_CYAN : COLOR_BOOT_BLUE,
                                          LV_PART_MAIN);
            lv_obj_set_style_bg_opa(s_ui.boot_charge_segments[index],
                                    active ? LV_OPA_COVER : LV_OPA_60,
                                    LV_PART_MAIN);
        }
        if (s_ui.boot_scan_line) {
            const int32_t scan_min_y = 32;
            const int32_t scan_range = s_ui.height - 66;
            lv_obj_set_y(s_ui.boot_scan_line,
                         scan_min_y + (scan_range * (int32_t)progress) / 100);
        }
    }
    return ESP_OK;
}

esp_err_t esp_bms_lvgl_ui_boot_finish(const esp_bms_dashboard_snapshot_t *snapshot)
{
    ESP_RETURN_ON_FALSE(snapshot, ESP_ERR_INVALID_ARG, TAG, "snapshot is required");
    ESP_RETURN_ON_FALSE(UI_FLAG(INITIALIZED), ESP_ERR_INVALID_STATE, TAG,
                        "UI is not initialized");

    s_ui.boot_active = false;
    boot_overlay_delete();
    apply_dashboard_snapshot(snapshot);
    show_dashboard_view();
    move_to_page(ESP_BMS_LVGL_PAGE_BATTERY, false);
    return ESP_OK;
}

static void ota_overlay_delete(void)
{
    if (s_ui.ota_overlay) {
        lv_obj_delete(s_ui.ota_overlay);
    }
    s_ui.ota_overlay = NULL;
    s_ui.ota_status = NULL;
    s_ui.ota_percent = NULL;
    s_ui.ota_warning = NULL;
    memset(s_ui.ota_bar_segments, 0, sizeof(s_ui.ota_bar_segments));
    s_ui.ota_active = false;
    UI_SET_FLAG(OTA_ACTIVE, false);
}

static lv_obj_t *ota_overlay_create(void)
{
    ota_overlay_delete();
    lv_obj_t *overlay = lv_obj_create(s_ui.root);
    clear_style(overlay);
    lv_obj_set_pos(overlay, 0, 0);
    lv_obj_set_size(overlay, s_ui.width, s_ui.height);
    lv_obj_set_style_bg_color(overlay, COLOR_DASHBOARD_BG, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(overlay, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_add_flag(overlay, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_FLOATING);
    lv_obj_clear_flag(overlay, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_move_foreground(overlay);
    s_ui.ota_overlay = overlay;

    for (int32_t x = 32; x < s_ui.width; x += 32) {
        (void)boot_line(overlay, x, 28, 1, s_ui.height - 56,
                        COLOR_BOOT_GRID, LV_OPA_COVER);
    }
    for (int32_t y = 40; y < s_ui.height - 24; y += 28) {
        (void)boot_line(overlay, 16, y, s_ui.width - 32, 1,
                        COLOR_BOOT_GRID, LV_OPA_COVER);
    }
    boot_corner_marks(overlay);

    lv_obj_t *title = label(overlay, 0, 12, s_ui.width, 18, &lv_font_montserrat_14);
    lv_label_set_text_static(title, "FIRMWARE UPDATE");
    lv_obj_set_style_text_align(title, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
    lv_obj_set_style_text_color(title, COLOR_BOOT_CYAN, LV_PART_MAIN);
    lv_obj_set_style_text_letter_space(title, 1, LV_PART_MAIN);

    lv_obj_t *warning = label(overlay, 16, 32, s_ui.width - 32, 18, &lv_font_montserrat_14);
    lv_obj_set_style_text_align(warning, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
    lv_obj_set_style_text_color(warning, COLOR_WARN, LV_PART_MAIN);
    (void)snprintf(s_ui.ota_warning_buf, sizeof(s_ui.ota_warning_buf), "DO NOT POWER OFF");
    lv_label_set_text_static(warning, s_ui.ota_warning_buf);
    s_ui.ota_warning = warning;

    lv_obj_t *percent = label(overlay,
                              0,
                              64,
                              s_ui.width,
                              lv_font_montserrat_48.line_height + 4,
                              &lv_font_montserrat_48);
    lv_obj_set_style_text_align(percent, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
    lv_obj_set_style_text_color(percent, COLOR_BOOT_CYAN, LV_PART_MAIN);
    (void)snprintf(s_ui.ota_percent_buf, sizeof(s_ui.ota_percent_buf), "0%%");
    lv_label_set_text_static(percent, s_ui.ota_percent_buf);
    s_ui.ota_percent = percent;

    const int32_t bar_w = s_ui.width - 80;
    const int32_t bar_x = (s_ui.width - bar_w) / 2;
    const int32_t bar_y = 136;
    const int32_t bar_h = 12;
    const int32_t gap = 2;
    const int32_t segment_w =
        (bar_w - ((int32_t)OTA_BAR_SEGMENT_COUNT - 1) * gap) /
        (int32_t)OTA_BAR_SEGMENT_COUNT;
    for (uint32_t index = 0U; index < OTA_BAR_SEGMENT_COUNT; ++index) {
        lv_obj_t *segment = lv_obj_create(overlay);
        clear_style(segment);
        lv_obj_set_pos(segment, bar_x + (int32_t)index * (segment_w + gap), bar_y);
        lv_obj_set_size(segment, segment_w, bar_h);
        lv_obj_set_style_bg_color(segment, COLOR_BOOT_DIM, LV_PART_MAIN);
        lv_obj_set_style_bg_opa(segment, LV_OPA_COVER, LV_PART_MAIN);
        lv_obj_set_style_radius(segment, 2, LV_PART_MAIN);
        lv_obj_clear_flag(segment, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
        s_ui.ota_bar_segments[index] = segment;
    }

    lv_obj_t *status = label(overlay,
                             16,
                             s_ui.height - 64,
                             s_ui.width - 32,
                             24,
                             &lv_font_montserrat_14);
    lv_obj_set_style_text_align(status, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
    lv_obj_set_style_text_color(status, COLOR_TEXT, LV_PART_MAIN);
    lv_obj_set_style_text_letter_space(status, 1, LV_PART_MAIN);
    (void)snprintf(s_ui.ota_status_buf, sizeof(s_ui.ota_status_buf), "UPLOADING");
    lv_label_set_text_static(status, s_ui.ota_status_buf);
    s_ui.ota_status = status;

    s_ui.ota_active = true;
    UI_SET_FLAG(OTA_ACTIVE, true);
    return overlay;
}

esp_err_t esp_bms_lvgl_ui_ota_update(uint8_t progress_percent,
                                     const char *status_text,
                                     bool failed)
{
    ESP_RETURN_ON_FALSE(UI_FLAG(INITIALIZED), ESP_ERR_INVALID_STATE, TAG,
                        "UI is not initialized");
    if (!s_ui.ota_active || !s_ui.ota_overlay) {
        ota_overlay_create();
    }

    const uint8_t progress = progress_percent > 100U ? 100U : progress_percent;
    char percent_text[sizeof(s_ui.ota_percent_buf)] = { 0 };
    (void)snprintf(percent_text, sizeof(percent_text), "%u%%", (unsigned)progress);
    gps_label_set(s_ui.ota_percent,
                  s_ui.ota_percent_buf,
                  sizeof(s_ui.ota_percent_buf),
                  percent_text);
    const uint32_t filled = progress == 0U
                                ? 0U
                                : (((uint32_t)progress * OTA_BAR_SEGMENT_COUNT) + 99U) /
                                      100U;
    for (uint32_t index = 0U; index < OTA_BAR_SEGMENT_COUNT; ++index) {
        lv_obj_t *segment = s_ui.ota_bar_segments[index];
        if (!segment) {
            continue;
        }
        const bool active = index < filled;
        lv_obj_set_style_bg_color(segment,
                                  active ? COLOR_BOOT_CYAN : COLOR_BOOT_DIM,
                                  LV_PART_MAIN);
        lv_obj_set_style_bg_opa(segment,
                                active ? LV_OPA_COVER : LV_OPA_60,
                                LV_PART_MAIN);
    }
    if (status_text && status_text[0] != '\0') {
        gps_label_set(s_ui.ota_status,
                      s_ui.ota_status_buf,
                      sizeof(s_ui.ota_status_buf),
                      status_text);
    }
    if (s_ui.ota_warning) {
        if (failed) {
            label_set_text_if_changed(s_ui.ota_warning, "UPDATE FAILED");
            lv_obj_set_style_text_color(s_ui.ota_warning, COLOR_BAD, LV_PART_MAIN);
            lv_obj_set_style_text_color(s_ui.ota_status, COLOR_BAD, LV_PART_MAIN);
        } else {
            label_set_text_if_changed(s_ui.ota_warning, "DO NOT POWER OFF");
            lv_obj_set_style_text_color(s_ui.ota_warning, COLOR_WARN, LV_PART_MAIN);
            lv_obj_set_style_text_color(s_ui.ota_status, COLOR_TEXT, LV_PART_MAIN);
        }
    }
    return ESP_OK;
}

esp_err_t esp_bms_lvgl_ui_ota_finish(void)
{
    ESP_RETURN_ON_FALSE(UI_FLAG(INITIALIZED), ESP_ERR_INVALID_STATE, TAG,
                        "UI is not initialized");
    ota_overlay_delete();
    /* OTA_FINISH 只在失败路径触发（成功路径直接 esp_restart 重启）。
       失败后回到热点共享页，方便用户重试，而不是停留在仪表首页。 */
    if (lv_obj_get_parent(s_ui.settings_page) != s_ui.root ||
        lv_obj_has_flag(s_ui.settings_page, LV_OBJ_FLAG_HIDDEN)) {
        show_settings_view();
    }
    settings_show_detail(SETTINGS_DETAIL_HOTSPOT);
    return ESP_OK;
}


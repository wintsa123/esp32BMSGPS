#include "esp_bms_lvgl_ui_internal.h"

static const esp_bms_instrument_theme_t DEFAULT_INSTRUMENT_THEME = {
    .layout = ESP_BMS_INSTRUMENT_LAYOUT_BAR,
    .background_rgb = 0x071018,
    .foreground_rgb = 0xe6f1f6,
    .accent_rgb = 0x44d5e8,
    .warning_rgb = 0xff635f,
};

bool instrument_theme_available(const esp_bms_instrument_theme_t *theme)
{
    return theme->layout == ESP_BMS_INSTRUMENT_LAYOUT_ARC ||
           theme->layout == ESP_BMS_INSTRUMENT_LAYOUT_BAR;
}

static void instrument_draw_text(lv_layer_t *layer,
                                 const lv_area_t *bounds,
                                 int32_t y,
                                 const lv_font_t *font,
                                 lv_color_t color,
                                 const char *text)
{
    lv_draw_label_dsc_t dsc;
    lv_draw_label_dsc_init(&dsc);
    dsc.font = font;
    dsc.color = color;
    dsc.align = LV_TEXT_ALIGN_CENTER;
    dsc.text = text;
    dsc.text_local = 1;
    const lv_area_t area = { bounds->x1, y, bounds->x2, y + font->line_height - 1 };
    lv_draw_label(layer, &dsc, &area);
}

static void instrument_draw_arc(lv_layer_t *layer,
                                int32_t x,
                                int32_t y,
                                int32_t radius,
                                uint32_t percent,
                                lv_color_t track,
                                lv_color_t value)
{
    lv_draw_arc_dsc_t arc;
    lv_draw_arc_dsc_init(&arc);
    arc.center.x = x;
    arc.center.y = y;
    arc.radius = (uint16_t)radius;
    arc.width = LV_MAX(4, radius / 12);
    arc.start_angle = 140;
    arc.end_angle = 400;
    arc.rounded = 1;
    arc.color = track;
    lv_draw_arc(layer, &arc);
    if (percent > 0U) {
        arc.end_angle = 140 + (int32_t)(260U * percent / 100U);
        arc.color = value;
        lv_draw_arc(layer, &arc);
    }
}

static void instrument_draw_bar(lv_layer_t *layer,
                                const lv_area_t *bounds,
                                int32_t y,
                                int32_t height,
                                uint32_t percent,
                                lv_color_t track,
                                lv_color_t value)
{
    const int32_t width = lv_area_get_width(bounds);
    lv_draw_rect_dsc_t bar;
    lv_draw_rect_dsc_init(&bar);
    bar.bg_opa = LV_OPA_COVER;
    bar.bg_color = track;
    bar.radius = height / 2;
    lv_area_t area = { bounds->x1, y, bounds->x2, y + height - 1 };
    lv_draw_rect(layer, &bar, &area);
    const int32_t fill = (int32_t)((uint32_t)width * percent / 100U);
    if (fill > 0) {
        area.x2 = area.x1 + fill - 1;
        bar.bg_color = value;
        lv_draw_rect(layer, &bar, &area);
    }
}

static void instrument_draw(lv_event_t *event)
{
#if CONFIG_ESP_BMS_LVGL_UI_DRAG_DIAGNOSTICS
    const int64_t draw_started_us = esp_timer_get_time();
#endif
    const instrument_view_t *view = lv_event_get_user_data(event);
    lv_layer_t *layer = lv_event_get_layer(event);
    lv_area_t bounds;
    lv_obj_get_coords(view->object, &bounds);
    const int32_t width = lv_area_get_width(&bounds);
    const int32_t height = lv_area_get_height(&bounds);
    const int32_t short_side = LV_MIN(width, height);
    const lv_font_t *speed_font = short_side < 180 ? &lv_font_montserrat_28
                                                    : &lv_font_montserrat_48;
    const lv_font_t *info_font = &lv_font_montserrat_14;
    const lv_color_t foreground = lv_color_hex(view->theme.foreground_rgb);
    const lv_color_t track = lv_color_mix(foreground, lv_color_hex(view->theme.background_rgb),
                                          LV_OPA_20);
    const bool imperial = view->speed_unit == ESP_BMS_SPEED_UNIT_MPH;
    const uint32_t maximum = imperial ? 1200U : 1800U;
    const uint32_t percent = view->speed_deci < 0 ? 0U :
        LV_MIN((uint32_t)view->speed_deci, maximum) * 100U / maximum;
    const lv_color_t value_color = lv_color_hex(percent >= 85U ? view->theme.warning_rgb :
                                                               view->theme.accent_rgb);
    const bool arc = view->theme.layout == ESP_BMS_INSTRUMENT_LAYOUT_ARC;
    const int32_t middle_y = bounds.y1 + height * 44 / 100;
    const int32_t speed_y = middle_y - speed_font->line_height / 2;
    if (arc) {
        instrument_draw_arc(layer, bounds.x1 + width / 2, middle_y,
                            short_side * 36 / 100, percent, track, value_color);
    } else {
        const int32_t margin = width / 10;
        const lv_area_t bar_bounds = { bounds.x1 + margin, bounds.y1,
                                       bounds.x2 - margin, bounds.y2 };
        instrument_draw_bar(layer, &bar_bounds, bounds.y1 + height * 64 / 100,
                            LV_MAX(6, short_side / 20), percent, track, value_color);
    }

    char speed[12] = "-";
    if (view->speed_deci >= 0) {
        snprintf(speed, sizeof(speed), "%u", ((unsigned)view->speed_deci + 5U) / 10U);
    }
    instrument_draw_text(layer, &bounds, speed_y, speed_font, foreground, speed);
    instrument_draw_text(layer, &bounds, speed_y + speed_font->line_height,
                         info_font, foreground, imperial ? "mph" : "km/h");

    if (!view->sweep) {
        char soc[12] = "SOC --";
        if (view->soc >= 0) {
            snprintf(soc, sizeof(soc), "SOC %u%%", (unsigned)view->soc);
        }
        const int32_t info_y = bounds.y1 + height * 82 / 100;
        lv_area_t left = bounds;
        lv_area_t right = bounds;
        left.x2 = bounds.x1 + width / 2 - 1;
        right.x1 = left.x2 + 1;
        const char gear[] = { 'G', 'E', 'A', 'R', ' ', view->gear, '\0' };
        instrument_draw_text(layer, &left, info_y, info_font, foreground, soc);
        instrument_draw_text(layer, &right, info_y, info_font, foreground, gear);
    }
#if CONFIG_ESP_BMS_LVGL_UI_DRAG_DIAGNOSTICS
    const uint32_t draw_elapsed_us = (uint32_t)(esp_timer_get_time() - draw_started_us);
    ++s_ui.instrument_draw_count;
    s_ui.instrument_draw_elapsed_us += draw_elapsed_us;
    s_ui.instrument_draw_max_us = LV_MAX(s_ui.instrument_draw_max_us, draw_elapsed_us);
#endif
}

void instrument_view_create(instrument_view_t *view, lv_obj_t *parent)
{
    lv_obj_t *object = lv_obj_create(parent);
    clear_style(object);
    lv_obj_set_size(object, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_bg_opa(object, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_clear_flag(object, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(object, instrument_draw, LV_EVENT_DRAW_MAIN, view);
    view->object = object;
    view->theme.layout = ESP_BMS_INSTRUMENT_LAYOUT_DEFAULT;
}

static void instrument_present(instrument_view_t *view,
                               const esp_bms_instrument_theme_t *theme,
                               esp_bms_speed_unit_t speed_unit,
                               int32_t speed_deci,
                               int16_t soc,
                               char gear,
                               bool sweep)
{
    if (view->theme.layout == theme->layout &&
        view->theme.background_rgb == theme->background_rgb &&
        view->theme.foreground_rgb == theme->foreground_rgb &&
        view->theme.accent_rgb == theme->accent_rgb &&
        view->theme.warning_rgb == theme->warning_rgb &&
        view->speed_unit == speed_unit && view->speed_deci == speed_deci &&
        view->soc == soc && view->gear == gear && view->sweep == sweep) {
        return;
    }

    const bool background_changed = view->theme.layout == ESP_BMS_INSTRUMENT_LAYOUT_DEFAULT ||
                                    view->theme.background_rgb != theme->background_rgb;
    view->theme = *theme;
    view->speed_unit = speed_unit;
    view->speed_deci = speed_deci;
    view->soc = soc;
    view->gear = gear;
    view->sweep = sweep;
    if (background_changed) {
        lv_obj_set_style_bg_color(view->object, lv_color_hex(theme->background_rgb), LV_PART_MAIN);
    }
    lv_obj_invalidate(view->object);
}

void instrument_view_update(instrument_view_t *view,
                            const esp_bms_dashboard_snapshot_t *snapshot)
{
    const esp_bms_instrument_theme_t *theme = &snapshot->instrument_theme;
    if (!instrument_theme_available(theme)) {
        theme = &DEFAULT_INSTRUMENT_THEME;
    }
    const char *gear = controller_gear_text(snapshot->controller_gear,
                                           SNAPSHOT_FLAG(snapshot, CONTROLLER_ONLINE),
                                           SNAPSHOT_FLAG(snapshot, CONTROLLER_GEAR_VALID));
    const int32_t speed = SNAPSHOT_FLAG(snapshot, SPEED_VALID) ? snapshot->speed_deci_units : -1;
    const int16_t soc = SNAPSHOT_FLAG(snapshot, BMS_ONLINE) && SNAPSHOT_FLAG(snapshot, SOC_VALID)
                            ? (int16_t)LV_MIN(snapshot->soc_percent, 100U) : -1;
    instrument_present(view, theme, snapshot->speed_unit, speed, soc, gear[0], false);
}

void instrument_view_sweep(instrument_view_t *view,
                           const esp_bms_instrument_theme_t *theme,
                           esp_bms_speed_unit_t speed_unit,
                           uint8_t progress)
{
    const uint32_t maximum = speed_unit == ESP_BMS_SPEED_UNIT_MPH ? 1200U : 1800U;
    const uint32_t phase = progress <= 50U ? progress * 2U : (100U - progress) * 2U;
    instrument_present(view, theme, speed_unit, (int32_t)(maximum * phase / 100U),
                       -1, '-', true);
}

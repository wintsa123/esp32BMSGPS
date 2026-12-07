/*
 * UI 模块: speed
 * 由 ui_split.py 从 esp_bms_lvgl_ui.c 拆分生成（按功能模块）。
 */
#include "esp_bms_lvgl_ui_internal.h"

#if ESP_BMS_FEATURE_DASHBOARD_S1000RR
#include "src/draw/lv_image_decoder_private.h"
#endif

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

lv_point_t speed_dashboard_point(int32_t x, int32_t y)
{
    const lv_point_t point = { .x = x, .y = y };
    return point;
}

void speed_dashboard_draw_triangle(lv_layer_t *layer,
                                          lv_point_t p0,
                                          lv_point_t p1,
                                          lv_point_t p2,
                                          lv_color_t color)
{
    lv_draw_triangle_dsc_t triangle;
    lv_draw_triangle_dsc_init(&triangle);
    triangle.p[0].x = p0.x;
    triangle.p[0].y = p0.y;
    triangle.p[1].x = p1.x;
    triangle.p[1].y = p1.y;
    triangle.p[2].x = p2.x;
    triangle.p[2].y = p2.y;
    triangle.color = color;
    triangle.opa = LV_OPA_COVER;
    lv_draw_triangle(layer, &triangle);
}

#if ESP_BMS_FEATURE_DASHBOARD_S1000RR
static const lv_color_t COLOR_SPEED_BAND_BLUE = LV_COLOR_MAKE(0x00, 0xb8, 0xf0);
static const lv_color_t COLOR_SPEED_BAND_DANGER = LV_COLOR_MAKE(0xc8, 0x24, 0x2f);
static const lv_color_t COLOR_SPEED_DIVIDER = LV_COLOR_MAKE(0x00, 0xc8, 0xf2);
#if ESP_BMS_FEATURE_GPS
static const lv_color_t COLOR_SPEED_GPS_OK = LV_COLOR_MAKE(0x43, 0xe3, 0x36);
#endif

static void speed_dashboard_draw_line(lv_layer_t *layer,
                                      lv_point_t start,
                                      lv_point_t end,
                                      lv_color_t color,
                                      int32_t width,
                                      bool rounded)
{
    lv_draw_line_dsc_t line;
    lv_draw_line_dsc_init(&line);
    line.p1.x = start.x;
    line.p1.y = start.y;
    line.p2.x = end.x;
    line.p2.y = end.y;
    line.color = color;
    line.width = width;
    line.opa = LV_OPA_COVER;
    line.round_start = rounded;
    line.round_end = rounded;
    lv_draw_line(layer, &line);
}

static void speed_dashboard_draw_rect(lv_layer_t *layer,
                                      lv_area_t area,
                                      lv_color_t color,
                                      bool filled,
                                      int32_t radius)
{
    lv_draw_rect_dsc_t rectangle;
    lv_draw_rect_dsc_init(&rectangle);
    rectangle.radius = radius;
    rectangle.bg_color = color;
    rectangle.bg_opa = filled ? LV_OPA_COVER : LV_OPA_TRANSP;
    rectangle.border_color = color;
    rectangle.border_opa = LV_OPA_COVER;
    rectangle.border_width = filled ? 0 : 1;
    lv_draw_rect(layer, &rectangle, &area);
}

static int32_t speed_dashboard_scaled_x(const lv_area_t *coords,
                                        bool portrait,
                                        int32_t coordinate)
{
    const int32_t base_width = portrait ? 240 : 320;
    return coords->x1 +
           (int32_t)((int64_t)coordinate * lv_area_get_width(coords) / base_width);
}

static int32_t speed_dashboard_scaled_y(const lv_area_t *coords,
                                        bool portrait,
                                        int32_t coordinate)
{
    const int32_t base_height = portrait ? 320 : 240;
    return coords->y1 +
           (int32_t)((int64_t)coordinate * lv_area_get_height(coords) / base_height);
}

typedef struct {
    uint16_t screen_width, screen_height;
    uint16_t x, y, width, height;
    uint16_t origin, length, danger;
    const uint16_t *rows;
    const uint8_t *runs;
    const uint16_t *starts;
    const uint16_t *slopes;
} speed_bar_mask_t;

#include "ui_dashboard_speed_bar_asset.inc"

static const uint8_t speed_bar_image_marker;
static const lv_image_dsc_t speed_bar_image = {
    .header.magic = LV_IMAGE_HEADER_MAGIC,
    .data = &speed_bar_image_marker,
};

static const speed_bar_mask_t *speed_bar_mask(bool is_portrait)
{
    return is_portrait ? &portrait : &landscape;
}

static lv_area_t speed_bar_bounds(const speed_bar_mask_t *mask, int32_t width, int32_t height)
{
    return (lv_area_t) {
        .x1 = mask->x * width / mask->screen_width,
        .y1 = mask->y * height / mask->screen_height,
        .x2 = (mask->x + mask->width) * width / mask->screen_width - 1,
        .y2 = (mask->y + mask->height) * height / mask->screen_height - 1,
    };
}

static uint32_t speed_bar_progress(const speed_bar_mask_t *mask,
                                   const esp_bms_dashboard_snapshot_t *snapshot)
{
    if (!SNAPSHOT_FLAG(snapshot, SPEED_VALID)) {
        return 0U;
    }
    const uint32_t maximum = snapshot->speed_unit == ESP_BMS_SPEED_UNIT_MPH ? 1200U : 1800U;
    const uint32_t speed = LV_MIN(snapshot->speed_deci_units, maximum);
    return (speed * mask->length + maximum - 1U) / maximum;
}

static lv_result_t speed_bar_info(lv_image_decoder_t *decoder, lv_image_decoder_dsc_t *dsc,
                                  lv_image_header_t *header)
{
    (void)decoder;
    if (dsc->src != &speed_bar_image) {
        return LV_RESULT_INVALID;
    }
    const speed_bar_mask_t *mask = speed_bar_mask(s_ui.width < s_ui.height);
    const lv_area_t bounds = speed_bar_bounds(mask, s_ui.width, s_ui.height);
    *header = (lv_image_header_t) {
        .magic = LV_IMAGE_HEADER_MAGIC,
        .cf = LV_COLOR_FORMAT_ARGB8888,
        .w = lv_area_get_width(&bounds),
        .h = lv_area_get_height(&bounds),
        .stride = 4 * lv_area_get_width(&bounds),
    };
    return LV_RESULT_OK;
}

static lv_result_t speed_bar_open(lv_image_decoder_t *decoder, lv_image_decoder_dsc_t *dsc)
{
    (void)decoder;
    /* Frames depend on the current speed. The decoder only allocates one scanline. */
    dsc->args.no_cache = true;
    return LV_RESULT_OK;
}

static lv_color32_t speed_bar_pixel(const speed_bar_mask_t *mask, uint8_t sample,
                                    int32_t axis, int32_t across, uint32_t progress)
{
    if (sample == 0) {
        return (lv_color32_t){ 0 };
    }
    const bool danger = axis >= mask->danger;
    lv_color_t color = danger ? speed_bar_danger_color : speed_bar_idle;
    if (!danger && (uint32_t)axis < progress) {
        const uint32_t depth = LV_MAX(0, across - mask->starts[axis]);
        const uint32_t phase = (uint32_t)axis + (depth * mask->slopes[axis] + 512U) / 1024U;
        if (phase < progress) {
            const uint32_t gradient_index = phase * (ARRAY_SIZE(speed_bar_gradient) - 1U) /
                                            LV_MAX(1U, progress - 1U);
            color = speed_bar_gradient[gradient_index];
        }
    }
    const uint8_t highlight = (sample & 0x0fU) * 17U;
    if (highlight) {
        color = lv_color_mix(danger ? speed_bar_danger_tick : speed_bar_tick, color, highlight);
    }
    return (lv_color32_t){ .red = color.red, .green = color.green, .blue = color.blue,
                          .alpha = (sample >> 4) * 17U };
}

static lv_result_t speed_bar_decode_row(lv_image_decoder_t *decoder, lv_image_decoder_dsc_t *dsc,
                                        const lv_area_t *full_area, lv_area_t *decoded_area)
{
    (void)decoder;
    if (decoded_area->y1 == LV_COORD_MIN) {
        *decoded_area = *full_area;
        dsc->user_data = lv_draw_buf_create(lv_area_get_width(full_area), 1,
                                            LV_COLOR_FORMAT_ARGB8888, LV_STRIDE_AUTO);
        if (!dsc->user_data) {
            return LV_RESULT_INVALID;
        }
    } else if (++decoded_area->y1 > full_area->y2) {
        return LV_RESULT_INVALID;
    }
    decoded_area->y2 = decoded_area->y1;

    const bool is_portrait = s_ui.width < s_ui.height;
    const speed_bar_mask_t *mask = speed_bar_mask(is_portrait);
    const uint32_t progress = s_ui.speed_bar_fill;
    const int32_t row = decoded_area->y1 * mask->height / dsc->header.h;
    const int32_t source_y = mask->y + row;
    const uint8_t *run = mask->runs + mask->rows[row];
    int32_t run_end = run[0];
    lv_draw_buf_t *buffer = dsc->user_data;
    lv_color32_t *line = (lv_color32_t *)buffer->data;
    for (int32_t x = decoded_area->x1; x <= decoded_area->x2; ++x) {
        const int32_t column = x * mask->width / dsc->header.w;
        while (column >= run_end) {
            run += 2;
            run_end += run[0];
        }
        const int32_t source_x = mask->x + column;
        const int32_t axis = is_portrait ? mask->origin - source_y : source_x - mask->origin;
        *line++ = speed_bar_pixel(mask, run[1], axis, is_portrait ? source_x : source_y, progress);
    }
    dsc->decoded = buffer;
    return LV_RESULT_OK;
}

static void speed_bar_close(lv_image_decoder_t *decoder, lv_image_decoder_dsc_t *dsc)
{
    (void)decoder;
    if (dsc->user_data) {
        lv_draw_buf_destroy(dsc->user_data);
    }
}

static void speed_bar_register_decoder(void)
{
    for (lv_image_decoder_t *decoder = lv_image_decoder_get_next(NULL); decoder;
         decoder = lv_image_decoder_get_next(decoder)) {
        if (decoder->info_cb == speed_bar_info) {
            return;
        }
    }
    lv_image_decoder_t *registered = lv_image_decoder_create();
    if (registered) {
        lv_image_decoder_set_info_cb(registered, speed_bar_info);
        lv_image_decoder_set_open_cb(registered, speed_bar_open);
        lv_image_decoder_set_get_area_cb(registered, speed_bar_decode_row);
        lv_image_decoder_set_close_cb(registered, speed_bar_close);
    }
}

static void speed_bar_draw(lv_layer_t *layer, const lv_area_t *coords, bool is_portrait)
{
    lv_area_t bounds = speed_bar_bounds(speed_bar_mask(is_portrait),
                                       lv_area_get_width(coords), lv_area_get_height(coords));
    lv_area_move(&bounds, coords->x1, coords->y1);
    lv_draw_image_dsc_t draw;
    lv_draw_image_dsc_init(&draw);
    draw.src = &speed_bar_image;
    lv_draw_image(layer, &draw, &bounds);
}

static uint32_t speed_dashboard_battery_active_segments(
    const esp_bms_dashboard_snapshot_t *snapshot)
{
    if (!SNAPSHOT_FLAG(snapshot, BMS_ONLINE) || !SNAPSHOT_FLAG(snapshot, SOC_VALID)) {
        return 0U;
    }
    const uint32_t soc = snapshot->soc_percent > 100U ? 100U : snapshot->soc_percent;
    return (soc * 8U + 99U) / 100U;
}

static uint32_t speed_dashboard_render_signature(
    const esp_bms_dashboard_snapshot_t *snapshot)
{
    const bool bms_online = SNAPSHOT_FLAG(snapshot, BMS_ONLINE);
    uint32_t signature = s_ui.speed_bar_fill << 16;
#if ESP_BMS_FEATURE_GPS
    signature |= s_ui.speed_gps_fix_valid ? UINT32_C(1) << 7 : 0U;
#endif
    signature |= bms_online ? UINT32_C(1) << 8 : 0U;
    signature |= bms_online && SNAPSHOT_FLAG(snapshot, SOC_VALID)
                     ? UINT32_C(1) << 9
                     : 0U;
    signature |= speed_dashboard_battery_active_segments(snapshot) << 10;
    const bool controller_online = SNAPSHOT_FLAG(snapshot, CONTROLLER_ONLINE);
    signature |= controller_online && SNAPSHOT_FLAG(snapshot, CONTROLLER_TEMP_VALID)
                     ? UINT32_C(1) << 14
                     : 0U;
    signature |= controller_online && SNAPSHOT_FLAG(snapshot, MOTOR_TEMP_VALID)
                     ? UINT32_C(1) << 15
                     : 0U;
    return signature;
}

static void speed_dashboard_draw_battery(lv_layer_t *layer,
                                         const lv_area_t *coords,
                                         bool portrait,
                                         const esp_bms_dashboard_snapshot_t *snapshot)
{
    if (!SNAPSHOT_FLAG(snapshot, BMS_ONLINE)) {
        return;
    }
    const int32_t x = speed_dashboard_scaled_x(coords, portrait, 8);
    const int32_t y = speed_dashboard_scaled_y(coords, portrait, portrait ? 6 : 8);
    const int32_t width = speed_dashboard_scaled_x(coords, portrait, 1) - coords->x1;
    const int32_t height = speed_dashboard_scaled_y(coords, portrait, 1) - coords->y1;
    const int32_t battery_width = width > 0 ? width : 1;
    const int32_t battery_height = height > 0 ? height : 1;
    speed_dashboard_draw_rect(layer,
                              (lv_area_t){ x, y + battery_height, x + 6 * battery_width, y + 16 * battery_height },
                              COLOR_WHITE,
                              true,
                              1);
    speed_dashboard_draw_rect(layer,
                              (lv_area_t){ x + 2 * battery_width, y, x + 4 * battery_width, y + battery_height },
                              COLOR_WHITE,
                              true,
                              0);

    if (!SNAPSHOT_FLAG(snapshot, SOC_VALID)) {
        return;
    }
    const uint32_t active = speed_dashboard_battery_active_segments(snapshot);
    const int32_t start_x = x + 11 * battery_width;
    const int32_t segment_y = y + battery_height;
    for (uint32_t index = 0U; index < active; ++index) {
        const int32_t left = start_x + (int32_t)(index * 4U * battery_width);
        const lv_point_t p0 = speed_dashboard_point(left + battery_width, segment_y);
        const lv_point_t p1 = speed_dashboard_point(left + 4 * battery_width, segment_y);
        const lv_point_t p2 = speed_dashboard_point(left + 3 * battery_width,
                                                     segment_y + 15 * battery_height);
        const lv_point_t p3 = speed_dashboard_point(left, segment_y + 15 * battery_height);
        speed_dashboard_draw_triangle(layer, p0, p1, p2, COLOR_WHITE);
        speed_dashboard_draw_triangle(layer, p0, p2, p3, COLOR_WHITE);
    }
}

#if ESP_BMS_FEATURE_GPS
static void speed_dashboard_draw_satellite(lv_layer_t *layer,
                                           const lv_area_t *coords,
                                           bool portrait,
                                           bool gps_fix_valid)
{
    const int32_t x = speed_dashboard_scaled_x(coords, portrait, portrait ? 35 : 145);
    const int32_t y = speed_dashboard_scaled_y(coords, portrait, portrait ? 29 : 8);
    const int32_t width = speed_dashboard_scaled_x(coords, portrait, 1) - coords->x1;
    const int32_t height = speed_dashboard_scaled_y(coords, portrait, 1) - coords->y1;
    const int32_t icon_width = width > 0 ? width : 1;
    const int32_t icon_height = height > 0 ? height : 1;
    const lv_point_t top = speed_dashboard_point(x + 7 * icon_width, y + 2 * icon_height);
    const lv_point_t right = speed_dashboard_point(x + 12 * icon_width, y + 7 * icon_height);
    const lv_point_t bottom = speed_dashboard_point(x + 7 * icon_width, y + 12 * icon_height);
    const lv_point_t left = speed_dashboard_point(x + 2 * icon_width, y + 7 * icon_height);
    speed_dashboard_draw_triangle(layer, top, right, bottom, COLOR_WHITE);
    speed_dashboard_draw_triangle(layer, top, bottom, left, COLOR_WHITE);
    speed_dashboard_draw_line(layer,
                              speed_dashboard_point(x + icon_width, y + icon_height),
                              speed_dashboard_point(x + 5 * icon_width, y + 5 * icon_height),
                              COLOR_WHITE,
                              3,
                              false);
    speed_dashboard_draw_line(layer,
                              speed_dashboard_point(x + 9 * icon_width, y + 9 * icon_height),
                              speed_dashboard_point(x + 14 * icon_width, y + 14 * icon_height),
                              COLOR_WHITE,
                              3,
                              false);
    speed_dashboard_draw_line(layer,
                              speed_dashboard_point(x + 7 * icon_width, y + 12 * icon_height),
                              speed_dashboard_point(x + 3 * icon_width, y + 16 * icon_height),
                              COLOR_WHITE,
                              1,
                              false);
    speed_dashboard_draw_rect(layer,
                              (lv_area_t){ x + 15 * icon_width, y + icon_height,
                                           x + 20 * icon_width, y + 6 * icon_height },
                              gps_fix_valid ? COLOR_SPEED_GPS_OK : COLOR_WARN,
                              true,
                              LV_RADIUS_CIRCLE);
}
#endif

static void speed_dashboard_draw_event_cb(lv_event_t *event)
{
#if CONFIG_ESP_BMS_LVGL_UI_DRAG_DIAGNOSTICS
    const int64_t draw_started_us = esp_timer_get_time();
#endif
    lv_obj_t *object = lv_event_get_target_obj(event);
    lv_layer_t *layer = lv_event_get_layer(event);
    lv_area_t coords;
    lv_obj_get_coords(object, &coords);
    const bool portrait = lv_area_get_width(&coords) < lv_area_get_height(&coords);
    const esp_bms_dashboard_snapshot_t *snapshot = &s_ui.last_snapshot;
    speed_bar_draw(layer, &coords, portrait);
    const int32_t divider_y = speed_dashboard_scaled_y(&coords, portrait, portrait ? 47 : 31);
    speed_dashboard_draw_line(layer,
                              speed_dashboard_point(speed_dashboard_scaled_x(&coords, portrait, 8),
                                                    divider_y),
                              speed_dashboard_point(speed_dashboard_scaled_x(&coords, portrait,
                                                                            portrait ? 232 : 312),
                                                    divider_y),
                              COLOR_SPEED_DIVIDER, 1, false);
    const bool compact = lv_area_get_width(&coords) < 180 ||
                         lv_area_get_height(&coords) < 180;
    if (!compact) {
        speed_dashboard_draw_battery(layer, &coords, portrait, snapshot);
#if ESP_BMS_FEATURE_GPS
        speed_dashboard_draw_satellite(layer,
                                       &coords,
                                       portrait,
                                       s_ui.speed_gps_fix_valid);
#endif
    }
    const bool controller_online = SNAPSHOT_FLAG(snapshot, CONTROLLER_ONLINE);
    const bool controller_temp_visible = controller_online &&
                                         SNAPSHOT_FLAG(snapshot, CONTROLLER_TEMP_VALID);
    const bool motor_temp_visible = controller_online &&
                                    SNAPSHOT_FLAG(snapshot, MOTOR_TEMP_VALID);
    lv_draw_label_dsc_t prefix;
    lv_draw_label_dsc_init(&prefix);
    prefix.font = &settings_zh_13;
    prefix.color = COLOR_TEXT;
    prefix.opa = LV_OPA_COVER;
    prefix.text_static = 1;
    if (!compact && controller_temp_visible) {
        prefix.text = ui_t("控", "CTRL");
        const lv_area_t area = {
            .x1 = speed_dashboard_scaled_x(&coords, portrait, portrait ? 96 : 188),
            .y1 = speed_dashboard_scaled_y(&coords, portrait, portrait ? 32 : 11),
            .x2 = speed_dashboard_scaled_x(&coords, portrait, portrait ? 111 : 203),
            .y2 = speed_dashboard_scaled_y(&coords, portrait, portrait ? 46 : 25),
        };
        lv_draw_label(layer, &prefix, &area);
    }
    if (!compact && motor_temp_visible) {
        prefix.text = ui_t("电机", "MOTOR");
        const lv_area_t area = {
            .x1 = speed_dashboard_scaled_x(&coords, portrait, portrait ? 170 : 250),
            .y1 = speed_dashboard_scaled_y(&coords, portrait, portrait ? 32 : 11),
            .x2 = speed_dashboard_scaled_x(&coords, portrait, portrait ? 201 : 281),
            .y2 = speed_dashboard_scaled_y(&coords, portrait, portrait ? 46 : 25),
        };
        lv_draw_label(layer, &prefix, &area);
    }
#if CONFIG_ESP_BMS_LVGL_UI_DRAG_DIAGNOSTICS
    const int64_t elapsed_us = esp_timer_get_time() - draw_started_us;
    const uint32_t bounded_elapsed_us = elapsed_us > UINT32_MAX
                                            ? UINT32_MAX
                                            : (uint32_t)elapsed_us;
    s_ui.speed_art_draw_count++;
    s_ui.speed_art_draw_elapsed_us += bounded_elapsed_us;
    if (bounded_elapsed_us > s_ui.speed_art_draw_max_us) {
        s_ui.speed_art_draw_max_us = bounded_elapsed_us;
    }
#endif
}

static void speed_dashboard_apply_layout(void)
{
    const bool portrait = s_ui.width < s_ui.height;
    const int32_t base_width = portrait ? 240 : 320;
    const int32_t base_height = portrait ? 320 : 240;
    const bool compact = s_ui.width < 180 || s_ui.height < 180;
#define SPEED_X(value) ((int32_t)((int64_t)(value) * s_ui.width / base_width))
#define SPEED_Y(value) ((int32_t)((int64_t)(value) * s_ui.height / base_height))
    const int32_t status_y = SPEED_Y(portrait ? 5 : 7);
    const int32_t status_height = SPEED_Y(20);
    const int32_t consumption_y = status_y + 1;
    const int32_t temperature_y = SPEED_Y(portrait ? 30 : 9);
    lv_obj_set_pos(s_ui.speed_art, 0, 0);
    lv_obj_set_size(s_ui.speed_art, s_ui.width, s_ui.height);
    if (portrait) {
        lv_obj_set_pos(s_ui.speed, SPEED_X(14), SPEED_Y(58));
        lv_obj_set_size(s_ui.speed, SPEED_X(104), SPEED_Y(52));
        lv_obj_set_pos(s_ui.gps_speed_unit, SPEED_X(20), SPEED_Y(105));
        lv_obj_set_size(s_ui.gps_speed_unit, SPEED_X(76), SPEED_Y(26));
        lv_obj_set_pos(s_ui.speed_soc, SPEED_X(90), status_y);
        lv_obj_set_size(s_ui.speed_soc, SPEED_X(30), status_height);
        lv_obj_set_pos(s_ui.speed_consumption, SPEED_X(58), consumption_y);
        lv_obj_set_size(s_ui.speed_consumption, SPEED_X(174), status_height);
        lv_obj_set_pos(s_ui.speed_controller_temp, SPEED_X(98), temperature_y);
        lv_obj_set_size(s_ui.speed_controller_temp, SPEED_X(44), status_height);
        lv_obj_set_pos(s_ui.speed_motor_temp, SPEED_X(184), temperature_y);
        lv_obj_set_size(s_ui.speed_motor_temp, SPEED_X(48), status_height);
        lv_obj_set_pos(s_ui.speed_gear, SPEED_X(167), SPEED_Y(230));
        lv_obj_set_size(s_ui.speed_gear, SPEED_X(40), SPEED_Y(44));
        lv_obj_set_pos(s_ui.gps_detail, SPEED_X(112), SPEED_Y(278));
        lv_obj_set_size(s_ui.gps_detail, SPEED_X(120), SPEED_Y(34));
        static const int16_t positions[SPEED_DASHBOARD_SCALE_LABEL_COUNT][2] = {
            { 16, 264 }, { 56, 218 }, { 101, 160 }, { 139, 111 }, { 178, 67 }, { 207, 51 },
        };
        for (uint32_t index = 0U; index < SPEED_DASHBOARD_SCALE_LABEL_COUNT; ++index) {
            lv_obj_set_pos(s_ui.speed_scale_labels[index], SPEED_X(positions[index][0]), SPEED_Y(positions[index][1]));
            lv_obj_set_size(s_ui.speed_scale_labels[index], SPEED_X(34), SPEED_Y(18));
        }
    } else {
        lv_obj_set_pos(s_ui.speed, 0, SPEED_Y(56));
        lv_obj_set_size(s_ui.speed, SPEED_X(94), SPEED_Y(52));
        lv_obj_set_pos(s_ui.gps_speed_unit, SPEED_X(98), SPEED_Y(78));
        lv_obj_set_size(s_ui.gps_speed_unit, SPEED_X(68), SPEED_Y(26));
        lv_obj_set_pos(s_ui.speed_soc, SPEED_X(90), status_y);
        lv_obj_set_size(s_ui.speed_soc, SPEED_X(30), status_height);
        lv_obj_set_pos(s_ui.speed_consumption, SPEED_X(54), consumption_y);
        lv_obj_set_size(s_ui.speed_consumption, SPEED_X(86), status_height);
        lv_obj_set_pos(s_ui.speed_controller_temp, SPEED_X(190), temperature_y);
        lv_obj_set_size(s_ui.speed_controller_temp, SPEED_X(44), status_height);
        lv_obj_set_pos(s_ui.speed_motor_temp, SPEED_X(270), temperature_y);
        lv_obj_set_size(s_ui.speed_motor_temp, SPEED_X(42), status_height);
        lv_obj_set_pos(s_ui.speed_gear, SPEED_X(269), SPEED_Y(153));
        lv_obj_set_size(s_ui.speed_gear, SPEED_X(38), SPEED_Y(40));
        lv_obj_set_pos(s_ui.gps_detail, SPEED_X(196), SPEED_Y(195));
        lv_obj_set_size(s_ui.gps_detail, SPEED_X(120), SPEED_Y(34));
        static const int16_t positions[SPEED_DASHBOARD_SCALE_LABEL_COUNT][2] = {
            { 8, 168 }, { 53, 148 }, { 111, 124 }, { 174, 102 }, { 244, 84 }, { 286, 80 },
        };
        for (uint32_t index = 0U; index < SPEED_DASHBOARD_SCALE_LABEL_COUNT; ++index) {
            lv_obj_set_pos(s_ui.speed_scale_labels[index], SPEED_X(positions[index][0]), SPEED_Y(positions[index][1]));
            lv_obj_set_size(s_ui.speed_scale_labels[index], SPEED_X(34), SPEED_Y(18));
        }
    }
    lv_obj_set_style_text_font(s_ui.speed,
                               compact ? &lv_font_montserrat_28 : &lv_font_montserrat_48,
                               LV_PART_MAIN);
    lv_obj_set_style_text_font(s_ui.gps_speed_unit,
                               compact ? &lv_font_montserrat_14 : &lv_font_montserrat_24,
                               LV_PART_MAIN);
    lv_obj_set_style_text_font(s_ui.speed_soc, &settings_zh_16, LV_PART_MAIN);
    lv_obj_set_style_text_font(s_ui.speed_consumption, &settings_zh_16, LV_PART_MAIN);
    lv_obj_set_style_text_font(s_ui.speed_controller_temp, &settings_zh_16, LV_PART_MAIN);
    lv_obj_set_style_text_font(s_ui.speed_motor_temp, &settings_zh_16, LV_PART_MAIN);
    lv_obj_set_style_text_align(s_ui.speed_controller_temp, LV_TEXT_ALIGN_RIGHT, LV_PART_MAIN);
    lv_obj_set_style_text_align(s_ui.speed_motor_temp, LV_TEXT_ALIGN_RIGHT, LV_PART_MAIN);
    const int32_t gear_height = SPEED_Y(portrait ? 44 : 40);
    const int32_t gear_font_height = compact ? (int32_t)lv_font_montserrat_24.line_height :
                                               (int32_t)lv_font_montserrat_28.line_height;
    const int32_t gear_padding = (gear_height - gear_font_height) / 2;
    lv_obj_set_style_text_font(s_ui.speed_gear,
                               compact ? &lv_font_montserrat_24 : &lv_font_montserrat_28,
                               LV_PART_MAIN);
    lv_obj_set_style_text_align(s_ui.speed_gear, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
    lv_obj_set_style_pad_top(s_ui.speed_gear, gear_padding, LV_PART_MAIN);
    lv_obj_set_style_pad_bottom(s_ui.speed_gear, gear_padding, LV_PART_MAIN);
#undef SPEED_X
#undef SPEED_Y
}

void set_s1000rr_dashboard(const esp_bms_dashboard_snapshot_t *snapshot)
{
    s_ui.speed_bar_fill = speed_bar_progress(speed_bar_mask(s_ui.width < s_ui.height), snapshot);
    s_ui.speed_gps_fix_valid = SNAPSHOT_FLAG(snapshot, GPS_FIX_VALID);

    char text[32];
    const bool compact = s_ui.width < 180 || s_ui.height < 180;
    const bool bms_online = SNAPSHOT_FLAG(snapshot, BMS_ONLINE);
    if (SNAPSHOT_FLAG(snapshot, SPEED_VALID)) {
        snprintf(text,
                 sizeof(text),
                 "%u",
                 (snapshot->speed_deci_units + 5U) / 10U);
    } else {
        snprintf(text, sizeof(text), "-");
    }
    gps_label_set(s_ui.speed, s_ui.gps_speed_buf, sizeof(s_ui.gps_speed_buf), text);
    gps_label_set(s_ui.gps_speed_unit,
                  s_ui.gps_speed_unit_buf,
                  sizeof(s_ui.gps_speed_unit_buf),
                  snapshot->speed_unit == ESP_BMS_SPEED_UNIT_MPH ? "mph" : "km/h");

    set_obj_hidden(s_ui.speed_soc, true);

    const char *consumption_unit = snapshot->speed_unit == ESP_BMS_SPEED_UNIT_MPH
                                       ? "Wh/mi"
                                       : "Wh/km";
    if (snapshot->average_consumption_valid) {
        const int32_t deci = snapshot->average_consumption_deci_wh_per_distance;
        const int32_t rounded = deci >= 0 ? (deci + 5) / 10 : (deci - 5) / 10;
        snprintf(text, sizeof(text), "%ld%s", (long)rounded, consumption_unit);
    } else {
        snprintf(text, sizeof(text), "--%s", consumption_unit);
    }
    gps_label_set(s_ui.speed_consumption,
                  s_ui.speed_consumption_buf,
                  sizeof(s_ui.speed_consumption_buf),
                  text);
    set_obj_hidden(s_ui.speed_consumption, compact || !bms_online);

    const bool controller_online = SNAPSHOT_FLAG(snapshot, CONTROLLER_ONLINE);
    const bool controller_temp_visible = controller_online &&
                                         SNAPSHOT_FLAG(snapshot, CONTROLLER_TEMP_VALID);
    const bool motor_temp_visible = controller_online &&
                                    SNAPSHOT_FLAG(snapshot, MOTOR_TEMP_VALID);
    if (controller_temp_visible) {
        snprintf(text, sizeof(text), "%dC", snapshot->controller_temp_c);
        gps_label_set(s_ui.speed_controller_temp,
                      s_ui.speed_controller_temp_buf,
                      sizeof(s_ui.speed_controller_temp_buf),
                      text);
    }
    if (motor_temp_visible) {
        snprintf(text, sizeof(text), "%dC", snapshot->motor_temp_c);
        gps_label_set(s_ui.speed_motor_temp,
                      s_ui.speed_motor_temp_buf,
                      sizeof(s_ui.speed_motor_temp_buf),
                      text);
    }
    gps_label_set(s_ui.speed_gear,
                  s_ui.speed_gear_buf,
                  sizeof(s_ui.speed_gear_buf),
                  controller_gear_text(snapshot->controller_gear,
                                       controller_online,
                                       SNAPSHOT_FLAG(snapshot, CONTROLLER_GEAR_VALID)));
    set_obj_hidden(s_ui.speed_controller_temp, compact || !controller_temp_visible);
    set_obj_hidden(s_ui.speed_motor_temp, compact || !motor_temp_visible);
    set_obj_hidden(s_ui.speed_gear, false);

    if (snapshot->gps_local_time_valid) {
        snprintf(text, sizeof(text), "%02u:%02u",
                 snapshot->gps_local_hour,
                 snapshot->gps_local_minute);
    } else {
        snprintf(text, sizeof(text), "--:--");
    }
    gps_label_set(s_ui.gps_detail, s_ui.gps_uptime_buf, sizeof(s_ui.gps_uptime_buf), text);

    static const uint16_t metric_scale[SPEED_DASHBOARD_SCALE_LABEL_COUNT] = {
        0U, 40U, 80U, 120U, 160U, 180U,
    };
    static const uint16_t imperial_scale[SPEED_DASHBOARD_SCALE_LABEL_COUNT] = {
        0U, 30U, 60U, 90U, 110U, 120U,
    };
    const uint16_t *scale = snapshot->speed_unit == ESP_BMS_SPEED_UNIT_MPH
                                ? imperial_scale
                                : metric_scale;
    for (uint32_t index = 0U; index < SPEED_DASHBOARD_SCALE_LABEL_COUNT; ++index) {
        snprintf(text, sizeof(text), "%u", scale[index]);
        gps_label_set(s_ui.speed_scale_labels[index],
                      s_ui.speed_scale_buf[index],
                      sizeof(s_ui.speed_scale_buf[index]),
                      text);
        set_obj_hidden(s_ui.speed_scale_labels[index], compact);
    }
    const uint32_t render_signature = speed_dashboard_render_signature(snapshot);
    if (s_ui.speed_art &&
        (!s_ui.speed_art_signature_valid || s_ui.speed_art_signature != render_signature)) {
        s_ui.speed_art_signature = render_signature;
        s_ui.speed_art_signature_valid = true;
        lv_obj_invalidate(s_ui.speed_art);
    }
}

static void s1000rr_page_deleted(lv_event_t *event)
{
    (void)event;
    s_ui.s1000rr_page = NULL;
    s_ui.speed_art_signature_valid = false;
}

void create_s1000rr_dashboard(lv_obj_t *parent)
{
    speed_bar_register_decoder();
    s_ui.s1000rr_page = lv_obj_create(parent);
    clear_style(s_ui.s1000rr_page);
    lv_obj_set_size(s_ui.s1000rr_page, s_ui.width, s_ui.height);
    lv_obj_set_style_bg_color(s_ui.s1000rr_page, COLOR_DASHBOARD_BG, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(s_ui.s1000rr_page, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_clear_flag(s_ui.s1000rr_page, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(s_ui.s1000rr_page, s1000rr_page_deleted, LV_EVENT_DELETE, NULL);
    s_ui.speed_art = lv_obj_create(s_ui.s1000rr_page);
    clear_style(s_ui.speed_art);
    lv_obj_clear_flag(s_ui.speed_art, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s_ui.speed_art,
                        speed_dashboard_draw_event_cb,
                        LV_EVENT_DRAW_MAIN,
                        NULL);

    s_ui.speed = controller_dashboard_label(s_ui.s1000rr_page,
                                            s_ui.gps_speed_buf,
                                            0,
                                            0,
                                            1,
                                            lv_font_montserrat_48.line_height,
                                            &lv_font_montserrat_48,
                                            COLOR_TEXT);
    lv_obj_set_style_text_align(s_ui.speed, LV_TEXT_ALIGN_RIGHT, LV_PART_MAIN);
    s_ui.gps_speed_unit = controller_dashboard_label(s_ui.s1000rr_page,
                                                     s_ui.gps_speed_unit_buf,
                                                     0,
                                                     0,
                                                     1,
                                                     lv_font_montserrat_24.line_height,
                                                     &lv_font_montserrat_24,
                                                     COLOR_TEXT);
    lv_obj_set_style_text_align(s_ui.gps_speed_unit, LV_TEXT_ALIGN_LEFT, LV_PART_MAIN);

    s_ui.speed_soc = controller_dashboard_label(s_ui.s1000rr_page,
                                                s_ui.speed_soc_buf,
                                                0, 0, 1,
                                                settings_zh_10.line_height,
                                                &settings_zh_10,
                                                COLOR_TEXT);
    lv_obj_set_style_text_align(s_ui.speed_soc, LV_TEXT_ALIGN_RIGHT, LV_PART_MAIN);
    set_obj_hidden(s_ui.speed_soc, true);
    s_ui.speed_consumption = controller_dashboard_label(s_ui.s1000rr_page,
                                                        s_ui.speed_consumption_buf,
                                                        0, 0, 1,
                                                        settings_zh_10.line_height,
                                                        &settings_zh_10,
                                                        COLOR_TEXT);
    lv_label_set_long_mode(s_ui.speed_consumption, LV_LABEL_LONG_MODE_CLIP);
    lv_obj_set_style_text_align(s_ui.speed_consumption, LV_TEXT_ALIGN_LEFT, LV_PART_MAIN);
    set_obj_hidden(s_ui.speed_consumption, true);
    s_ui.speed_controller_temp = controller_dashboard_label(s_ui.s1000rr_page,
                                                            s_ui.speed_controller_temp_buf,
                                                            0, 0, 1,
                                                            settings_zh_10.line_height,
                                                            &settings_zh_10,
                                                            COLOR_TEXT);
    lv_label_set_long_mode(s_ui.speed_controller_temp, LV_LABEL_LONG_MODE_CLIP);
    lv_obj_set_style_text_align(s_ui.speed_controller_temp, LV_TEXT_ALIGN_LEFT, LV_PART_MAIN);
    s_ui.speed_motor_temp = controller_dashboard_label(s_ui.s1000rr_page,
                                                       s_ui.speed_motor_temp_buf,
                                                       0, 0, 1,
                                                       settings_zh_10.line_height,
                                                       &settings_zh_10,
                                                       COLOR_TEXT);
    lv_label_set_long_mode(s_ui.speed_motor_temp, LV_LABEL_LONG_MODE_CLIP);
    lv_obj_set_style_text_align(s_ui.speed_motor_temp, LV_TEXT_ALIGN_LEFT, LV_PART_MAIN);
    s_ui.speed_gear = controller_dashboard_label(s_ui.s1000rr_page,
                                                 s_ui.speed_gear_buf,
                                                 0, 0, 1,
                                                 lv_font_montserrat_28.line_height,
                                                 &lv_font_montserrat_28,
                                                 COLOR_SPEED_BAND_BLUE);
    lv_obj_set_style_border_width(s_ui.speed_gear, 1, LV_PART_MAIN);
    lv_obj_set_style_border_color(s_ui.speed_gear, COLOR_DASHBOARD_BORDER, LV_PART_MAIN);
    lv_obj_set_style_radius(s_ui.speed_gear, 4, LV_PART_MAIN);
    lv_obj_set_style_bg_color(s_ui.speed_gear, COLOR_DASHBOARD_PANEL, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(s_ui.speed_gear, LV_OPA_70, LV_PART_MAIN);

    s_ui.gps_detail = controller_dashboard_label(s_ui.s1000rr_page,
                                                 s_ui.gps_uptime_buf,
                                                 0, 0, 1,
                                                 lv_font_montserrat_24.line_height,
                                                 &lv_font_montserrat_24,
                                                 COLOR_TEXT);
    lv_obj_set_style_text_align(s_ui.gps_detail, LV_TEXT_ALIGN_RIGHT, LV_PART_MAIN);
    for (uint32_t index = 0U; index < SPEED_DASHBOARD_SCALE_LABEL_COUNT; ++index) {
        s_ui.speed_scale_labels[index] = controller_dashboard_label(
            s_ui.s1000rr_page,
            s_ui.speed_scale_buf[index],
            0, 0, 1,
            lv_font_montserrat_14.line_height,
            &lv_font_montserrat_14,
            index + 1U == SPEED_DASHBOARD_SCALE_LABEL_COUNT
                ? COLOR_SPEED_BAND_DANGER
                : COLOR_TEXT);
    }
    speed_dashboard_apply_layout();
}
#endif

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

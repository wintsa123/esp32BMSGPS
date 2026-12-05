/*
 * UI 模块: quick
 * 由 ui_split.py 从 esp_bms_lvgl_ui.c 拆分生成（按功能模块）。
 */
#include "esp_bms_lvgl_ui_internal.h"

/* 文件内前向声明 */
static void quick_edit_set_pressed(bool pressed);
static void quick_level_apply_pointer_value(quick_level_kind_t kind, uint8_t value, bool committed);
static void quick_connectivity_toggle(uint32_t index);
static void quick_connectivity_timer_cb(lv_timer_t *timer);

enum {
    QUICK_CONNECTIVITY_DEBOUNCE_MS = 320,
    QUICK_CONNECTIVITY_RETRY_MS = 60,
    QUICK_CONNECTIVITY_TIMEOUT_MS = 2400,
};

static bool quick_level_tile_is_horizontal(void)
{
    return s_ui.width < s_ui.height;
}

int32_t abs_i32(int32_t value)
{
    return value < 0 ? -value : value;
}

int32_t clamp_i32(int32_t value, int32_t min_value, int32_t max_value)
{
    if (value < min_value) {
        return min_value;
    }
    if (value > max_value) {
        return max_value;
    }
    return value;
}

static void quick_rect_set(quick_tile_rect_t *rect, int32_t x, int32_t y, int32_t w, int32_t h)
{
    if (!rect) {
        return;
    }
    rect->x = (int16_t)x;
    rect->y = (int16_t)y;
    rect->w = (int16_t)w;
    rect->h = (int16_t)h;
}

static quick_layout_orientation_t quick_layout_orientation(int32_t width, int32_t height)
{
    return width < height ? QUICK_LAYOUT_PORTRAIT : QUICK_LAYOUT_LANDSCAPE;
}

static quick_panel_layout_t *quick_current_layout(void)
{
    return &s_ui.quick_layouts[quick_layout_orientation(s_ui.width, s_ui.height)];
}

static void quick_layout_make_default(quick_panel_layout_t *layout,
                                      int32_t width,
                                      int32_t height,
                                      bool portrait)
{
    if (!layout) {
        return;
    }

    memset(layout, 0, sizeof(*layout));
    layout->valid = true;

    const int32_t gap = 8;
    const int32_t quick_pad = 16;
    const int32_t grid_cols = portrait ? 2 : QUICK_PANEL_GRID_COLS;
    const int32_t grid_rows = QUICK_PANEL_GRID_SLOT_COUNT / grid_cols;
    const int32_t tile_w = (width - (quick_pad * 2) -
                            ((grid_cols - 1) * gap)) / grid_cols;
    const int32_t tile_h = (height - (quick_pad * 2) -
                            ((grid_rows - 1) * gap)) / grid_rows;
    int32_t quick_tile = tile_w < tile_h ? tile_w : tile_h;
    if (quick_tile < 1) {
        quick_tile = 1;
    }
    const int32_t quick_grid_w = (grid_cols * quick_tile) +
                                 ((grid_cols - 1) * gap);
    const int32_t quick_grid_h = (grid_rows * quick_tile) +
                                 ((grid_rows - 1) * gap);
    const int32_t quick_left = (width - quick_grid_w) / 2;
    const int32_t quick_top = (height - quick_grid_h) / 2;

    quick_tile_rect_t slots[QUICK_PANEL_GRID_SLOT_COUNT] = { 0 };
    for (uint32_t slot = 0; slot < QUICK_PANEL_GRID_SLOT_COUNT; ++slot) {
        const int32_t col = (int32_t)(slot % grid_cols);
        const int32_t row = (int32_t)(slot / grid_cols);
        quick_rect_set(&slots[slot],
                       quick_left + (col * (quick_tile + gap)),
                       quick_top + (row * (quick_tile + gap)),
                       quick_tile,
                       quick_tile);
    }

    _Static_assert(QUICK_PANEL_BUTTON_COUNT + 2 <= QUICK_PANEL_GRID_SLOT_COUNT,
                   "Quick panel needs two slots for the level group");
    layout->levels = slots[0];
    layout->levels.h = slots[grid_cols].y + slots[grid_cols].h - slots[0].y;
    for (uint32_t index = 0; index < QUICK_PANEL_BUTTON_COUNT; ++index) {
        const uint32_t slot = index + 1U;
        layout->items[index] = slots[slot < (uint32_t)grid_cols ? slot : slot + 1U];
    }
}

quick_panel_layout_t *quick_layout_ensure_current(void)
{
    quick_panel_layout_t *layout = quick_current_layout();
    if (!layout->valid) {
        quick_layout_make_default(layout,
                                  s_ui.width,
                                  s_ui.height,
                                  quick_layout_orientation(s_ui.width, s_ui.height) == QUICK_LAYOUT_PORTRAIT);
    }
    return layout;
}

static void quick_tile_x_anim_cb(void *obj, int32_t value)
{
    lv_obj_set_x((lv_obj_t *)obj, value);
}

static void quick_tile_y_anim_cb(void *obj, int32_t value)
{
    lv_obj_set_y((lv_obj_t *)obj, value);
}

static void quick_obj_stop_reorder_anim(lv_obj_t *obj)
{
    if (!obj) {
        return;
    }
    lv_anim_delete(obj, quick_tile_x_anim_cb);
    lv_anim_delete(obj, quick_tile_y_anim_cb);
}

static void quick_obj_apply_rect(lv_obj_t *obj, const quick_tile_rect_t *rect)
{
    if (!obj || !rect) {
        return;
    }
    quick_obj_stop_reorder_anim(obj);
    lv_obj_set_pos(obj, rect->x, rect->y);
    lv_obj_set_size(obj, rect->w, rect->h);
}

static void quick_obj_animate_to_rect(lv_obj_t *obj, const quick_tile_rect_t *rect)
{
    if (!obj || !rect) {
        return;
    }

    const int32_t current_x = lv_obj_get_x(obj);
    const int32_t current_y = lv_obj_get_y(obj);
    quick_obj_stop_reorder_anim(obj);
    lv_obj_set_size(obj, rect->w, rect->h);

    if (current_x != rect->x) {
        lv_anim_t anim;
        lv_anim_init(&anim);
        lv_anim_set_var(&anim, obj);
        lv_anim_set_values(&anim, current_x, rect->x);
        lv_anim_set_duration(&anim, QUICK_TILE_REORDER_MS);
        lv_anim_set_path_cb(&anim, lv_anim_path_ease_out);
        lv_anim_set_exec_cb(&anim, quick_tile_x_anim_cb);
        lv_anim_start(&anim);
    }
    if (current_y != rect->y) {
        lv_anim_t anim;
        lv_anim_init(&anim);
        lv_anim_set_var(&anim, obj);
        lv_anim_set_values(&anim, current_y, rect->y);
        lv_anim_set_duration(&anim, QUICK_TILE_REORDER_MS);
        lv_anim_set_path_cb(&anim, lv_anim_path_ease_out);
        lv_anim_set_exec_cb(&anim, quick_tile_y_anim_cb);
        lv_anim_start(&anim);
    }
}

static quick_tile_rect_t *quick_layout_rect_for_target(quick_panel_layout_t *layout,
                                                       quick_drag_target_kind_t target_kind,
                                                       uint8_t target_index)
{
    if (!layout) {
        return NULL;
    }
    if (target_kind == QUICK_DRAG_TARGET_LEVELS) {
        return &layout->levels;
    }
    if (target_kind == QUICK_DRAG_TARGET_ITEM && target_index < QUICK_PANEL_BUTTON_COUNT) {
        return &layout->items[target_index];
    }
    return NULL;
}

static lv_obj_t *quick_layout_obj_for_target(quick_drag_target_kind_t target_kind,
                                             uint8_t target_index)
{
    if (target_kind == QUICK_DRAG_TARGET_LEVELS) {
        return s_ui.quick_level_group;
    }
    if (target_kind == QUICK_DRAG_TARGET_ITEM && target_index < QUICK_PANEL_BUTTON_COUNT) {
        return s_ui.quick_panel_items[target_index];
    }
    return NULL;
}

static void quick_layout_apply_current(void)
{
    quick_panel_layout_t *layout = quick_layout_ensure_current();
    quick_obj_apply_rect(s_ui.quick_level_group, &layout->levels);
    for (uint32_t index = 0; index < QUICK_PANEL_BUTTON_COUNT; ++index) {
        quick_obj_apply_rect(s_ui.quick_panel_items[index], &layout->items[index]);
    }
    refresh_quick_level_layouts();
}

static bool quick_rect_contains_point(const quick_tile_rect_t *rect, int32_t x, int32_t y)
{
    return rect &&
           x >= rect->x &&
           x < (rect->x + rect->w) &&
           y >= rect->y &&
           y < (rect->y + rect->h);
}

static int32_t quick_rect_center_distance_sq(const quick_tile_rect_t *rect, int32_t x, int32_t y)
{
    if (!rect) {
        return INT32_MAX;
    }
    const int32_t dx = (rect->x + (rect->w / 2)) - x;
    const int32_t dy = (rect->y + (rect->h / 2)) - y;
    return (dx * dx) + (dy * dy);
}

static void quick_layout_find_drop_target(quick_panel_layout_t *layout,
                                          int32_t x,
                                          int32_t y,
                                          quick_drag_target_kind_t *target_kind,
                                          uint8_t *target_index)
{
    quick_drag_target_kind_t best_kind = QUICK_DRAG_TARGET_ITEM;
    uint8_t best_index = 0;
    int32_t best_distance = INT32_MAX;

    for (uint32_t slot = 0; slot < QUICK_PANEL_CONTROL_COUNT; ++slot) {
        const quick_drag_target_kind_t kind = slot == 0U ? QUICK_DRAG_TARGET_LEVELS : QUICK_DRAG_TARGET_ITEM;
        const uint8_t index = slot == 0U ? 0U : (uint8_t)(slot - 1U);
        quick_tile_rect_t *rect = quick_layout_rect_for_target(layout, kind, index);
        if (!rect) {
            continue;
        }
        if (quick_rect_contains_point(rect, x, y)) {
            best_kind = kind;
            best_index = index;
            break;
        }
        const int32_t distance = quick_rect_center_distance_sq(rect, x, y);
        if (distance < best_distance) {
            best_distance = distance;
            best_kind = kind;
            best_index = index;
        }
    }

    if (target_kind) {
        *target_kind = best_kind;
    }
    if (target_index) {
        *target_index = best_index;
    }
}

static bool quick_layout_update_drag_sort(void)
{
    if (!s_ui.quick_drag_obj || !UI_FLAG(QUICK_DRAG_MOVED)) {
        return false;
    }

    quick_panel_layout_t *layout = quick_layout_ensure_current();
    quick_tile_rect_t *source =
        quick_layout_rect_for_target(layout, s_ui.quick_drag_target_kind, s_ui.quick_drag_target_index);
    if (!source) {
        return false;
    }

    // 本次按压事件设置的新坐标尚未经过布局刷新。
    const int32_t center_x = lv_obj_get_style_x(s_ui.quick_drag_obj, LV_PART_MAIN) + lv_obj_get_width(s_ui.quick_drag_obj) / 2;
    const int32_t center_y = lv_obj_get_style_y(s_ui.quick_drag_obj, LV_PART_MAIN) + lv_obj_get_height(s_ui.quick_drag_obj) / 2;
    if (s_ui.quick_drag_target_kind == QUICK_DRAG_TARGET_LEVELS) {
        const quick_tile_rect_t current = layout->levels;
        const int32_t row_pitch = current.h - current.w;
        const int32_t cols = s_ui.width < s_ui.height ? 2 : QUICK_PANEL_GRID_COLS;
        const int32_t rows = QUICK_PANEL_GRID_SLOT_COUNT / cols;
        const int32_t grid_left = (s_ui.width - ((cols - 1) * row_pitch + current.w)) / 2;
        const int32_t grid_top = (s_ui.height - ((rows - 1) * row_pitch + current.w)) / 2;
        quick_tile_rect_t target = current;
        int32_t best_distance = quick_rect_center_distance_sq(&target, center_x, center_y);

        for (int32_t row = 0; row < rows; row += 2) {
            for (int32_t col = 0; col < cols; ++col) {
                quick_tile_rect_t candidate = current;
                candidate.x = grid_left + col * row_pitch;
                candidate.y = grid_top + row * row_pitch;
                const int32_t distance = quick_rect_center_distance_sq(&candidate, center_x, center_y);
                if (distance < best_distance) {
                    best_distance = distance;
                    target = candidate;
                }
            }
        }
        if (target.x == current.x && target.y == current.y) {
            return false;
        }

        for (uint32_t index = 0; index < QUICK_PANEL_BUTTON_COUNT; ++index) {
            quick_tile_rect_t *item = &layout->items[index];
            if (quick_rect_contains_point(&target, item->x, item->y)) {
                item->x = current.x;
                item->y += current.y - target.y;
                quick_obj_animate_to_rect(s_ui.quick_panel_items[index], item);
            }
        }
        layout->levels = target;
        return true;
    }
    quick_drag_target_kind_t target_kind = QUICK_DRAG_TARGET_NONE;
    uint8_t target_index = 0;
    quick_layout_find_drop_target(layout, center_x, center_y, &target_kind, &target_index);
    if (target_kind != QUICK_DRAG_TARGET_ITEM || target_index == s_ui.quick_drag_target_index) {
        return false;
    }

    quick_tile_rect_t *target = quick_layout_rect_for_target(layout, target_kind, target_index);
    lv_obj_t *target_obj = quick_layout_obj_for_target(target_kind, target_index);
    if (!target || !target_obj) {
        return false;
    }

    const quick_tile_rect_t moved_rect = *source;
    *source = *target;
    *target = moved_rect;
    quick_obj_animate_to_rect(target_obj, target);
    return true;
}

static void quick_layout_commit_drag_sort(void)
{
    if (!s_ui.quick_drag_obj) {
        quick_layout_apply_current();
        return;
    }

    (void)quick_layout_update_drag_sort();
    quick_panel_layout_t *layout = quick_layout_ensure_current();
    quick_tile_rect_t *target =
        quick_layout_rect_for_target(layout, s_ui.quick_drag_target_kind, s_ui.quick_drag_target_index);
    if (target) {
        quick_obj_animate_to_rect(s_ui.quick_drag_obj, target);
    } else {
        quick_layout_apply_current();
    }
    refresh_quick_level_layouts();
}

static const char *quick_level_icon(quick_level_kind_t kind)
{
    return kind == QUICK_LEVEL_BRIGHTNESS ? LV_SYMBOL_EYE_OPEN : LV_SYMBOL_VOLUME_MID;
}

uint8_t quick_level_current_value(quick_level_kind_t kind)
{
    switch (kind) {
    case QUICK_LEVEL_PHONE_VOLUME:
        return s_ui.quick_phone_volume_percent;
    case QUICK_LEVEL_VOLUME:
        return s_ui.quick_volume_percent;
    default:
        return s_ui.quick_brightness_percent;
    }
}

void quick_level_queue_value(quick_level_kind_t kind, uint8_t value, bool committed)
{
    if (kind == QUICK_LEVEL_PHONE_VOLUME) {
        if (!committed || !s_ui.quick_phone_volume_enabled || companion_phone_volume_set(value)) {
            return;
        }
        memset(&s_ui.pending_event, 0, sizeof(s_ui.pending_event));
        s_ui.pending_event.action = ESP_BMS_LVGL_ACTION_SET_PHONE_VOLUME;
        s_ui.pending_event.volume_percent = value;
        ACTION_EVENT_SET_FLAG(&s_ui.pending_event, VOLUME_PERCENT_VALID, true);
        ACTION_EVENT_SET_FLAG(&s_ui.pending_event, COMMITTED, true);
        return;
    }
    memset(&s_ui.pending_event, 0, sizeof(s_ui.pending_event));
    s_ui.pending_event.action = kind == QUICK_LEVEL_VOLUME ? ESP_BMS_LVGL_ACTION_SET_VOLUME :
                                                             ESP_BMS_LVGL_ACTION_SET_BRIGHTNESS;
    ACTION_EVENT_SET_FLAG(&s_ui.pending_event, COMMITTED, committed);
    ACTION_EVENT_SET_FLAG(&s_ui.pending_event, BRIGHTNESS_PERCENT_VALID, kind == QUICK_LEVEL_BRIGHTNESS);
    s_ui.pending_event.brightness_percent = kind == QUICK_LEVEL_BRIGHTNESS ? value : 0;
    ACTION_EVENT_SET_FLAG(&s_ui.pending_event, VOLUME_PERCENT_VALID, kind == QUICK_LEVEL_VOLUME);
    s_ui.pending_event.volume_percent = kind == QUICK_LEVEL_VOLUME ? value : 0;
    ACTION_EVENT_SET_FLAG(&s_ui.pending_event, VOLUME_FEEDBACK_VALID, kind == QUICK_LEVEL_VOLUME);
    s_ui.pending_event.volume_feedback_percent = kind == QUICK_LEVEL_VOLUME ? value : 0;
}

uint8_t quick_level_snap_drag_value(quick_level_kind_t kind, int32_t value)
{
    const int32_t min_value = kind == QUICK_LEVEL_BRIGHTNESS ? QUICK_BRIGHTNESS_MIN : QUICK_VOLUME_MIN;
    const int32_t max_value = kind == QUICK_LEVEL_BRIGHTNESS ? QUICK_BRIGHTNESS_MAX : QUICK_VOLUME_MAX;
    const int32_t clamped = clamp_i32(value, min_value, max_value);
    int32_t snapped = ((clamped + (QUICK_LEVEL_DRAG_STEP / 2)) / QUICK_LEVEL_DRAG_STEP) *
                      QUICK_LEVEL_DRAG_STEP;
    snapped = clamp_i32(snapped, min_value, max_value);
    return (uint8_t)snapped;
}

static void quick_level_overlay_update(quick_level_kind_t kind, uint8_t value)
{
    if (!UI_FLAG(QUICK_LEVEL_OVERLAY_ACTIVE) ||
        s_ui.quick_level_overlay_kind != (uint8_t)kind ||
        !s_ui.quick_level_overlay_track ||
        !s_ui.quick_level_overlay_fill ||
        !s_ui.quick_level_overlay_knob) {
        return;
    }

    const int32_t track_h = lv_obj_get_height(s_ui.quick_level_overlay_track);
    const int32_t track_w = lv_obj_get_width(s_ui.quick_level_overlay_track);
    if (track_h <= 0 || track_w <= 0) {
        return;
    }

    const uint8_t min_value = kind == QUICK_LEVEL_BRIGHTNESS ? QUICK_BRIGHTNESS_MIN : QUICK_VOLUME_MIN;
    const uint8_t max_value = kind == QUICK_LEVEL_BRIGHTNESS ? QUICK_BRIGHTNESS_MAX : QUICK_VOLUME_MAX;
    const int32_t range = max_value > min_value ? (int32_t)(max_value - min_value) : 1;
    const int32_t clamped = clamp_i32(value, min_value, max_value);

    const int32_t track_x = lv_obj_get_x(s_ui.quick_level_overlay_track);
    const int32_t track_y = lv_obj_get_y(s_ui.quick_level_overlay_track);
    if (UI_FLAG(QUICK_LEVEL_OVERLAY_HORIZONTAL)) {
        int32_t fill_w = ((clamped - min_value) * track_w) / range;
        fill_w = clamp_i32(fill_w, 4, track_w);
        lv_obj_set_pos(s_ui.quick_level_overlay_fill, 0, 0);
        lv_obj_set_size(s_ui.quick_level_overlay_fill, fill_w, track_h);
        lv_obj_set_pos(s_ui.quick_level_overlay_knob,
                       track_x + fill_w - 10,
                       track_y + (track_h / 2) - 10);
    } else {
        int32_t fill_h = ((clamped - min_value) * track_h) / range;
        fill_h = clamp_i32(fill_h, 4, track_h);
        lv_obj_set_pos(s_ui.quick_level_overlay_fill, 0, track_h - fill_h);
        lv_obj_set_size(s_ui.quick_level_overlay_fill, track_w, fill_h);
        lv_obj_set_pos(s_ui.quick_level_overlay_knob,
                       track_x + (track_w / 2) - 10,
                       track_y + track_h - fill_h - 10);
    }

    if (s_ui.quick_level_overlay_value) {
        label_set_text_fmt_if_changed(s_ui.quick_level_overlay_value,
                                      "%s %u%%",
                                      quick_level_icon(kind),
                                      (unsigned)clamped);
    }
}

static void quick_level_tile_update(quick_level_kind_t kind, uint8_t value)
{
    lv_obj_t *fill = kind == QUICK_LEVEL_PHONE_VOLUME ? s_ui.quick_volume_fill : s_ui.quick_brightness_fill;
    if (!fill) {
        return;
    }

    const int32_t minimum = kind == QUICK_LEVEL_BRIGHTNESS ? QUICK_BRIGHTNESS_MIN : QUICK_VOLUME_MIN;
    const int32_t maximum = kind == QUICK_LEVEL_BRIGHTNESS ? QUICK_BRIGHTNESS_MAX : QUICK_VOLUME_MAX;
    const int32_t progress = (value - minimum) * 100 / (maximum - minimum);
    const bool horizontal = quick_level_tile_is_horizontal();
    set_obj_hidden(fill, progress == 0);
    lv_obj_set_size(fill, lv_pct(horizontal ? progress : 100), lv_pct(horizontal ? 100 : progress));
}

void set_quick_brightness_value(uint8_t brightness_percent, bool queue, bool committed)
{
    // 滑动期间由触摸更新进度，避免旧快照覆盖预览值。
    if (!queue && s_ui.quick_level_drag_tile && s_ui.quick_level_drag_tile == s_ui.quick_brightness_tile) {
        return;
    }
    const uint8_t clamped = clamp_brightness_percent(brightness_percent);
    s_ui.quick_brightness_percent = clamped;
    quick_level_tile_update(QUICK_LEVEL_BRIGHTNESS, clamped);
    quick_level_overlay_update(QUICK_LEVEL_BRIGHTNESS, clamped);
    if (queue) {
        quick_level_queue_value(QUICK_LEVEL_BRIGHTNESS, clamped, committed);
    }
}

void set_quick_volume_value(uint8_t volume_percent, bool queue, bool committed)
{
    const uint8_t clamped = clamp_volume_percent(volume_percent);
    s_ui.quick_volume_percent = clamped;
    quick_level_overlay_update(QUICK_LEVEL_VOLUME, clamped);
    if (queue) {
        quick_level_queue_value(QUICK_LEVEL_VOLUME, clamped, committed);
    }
}

void refresh_quick_level_layouts(void)
{
    set_quick_brightness_value(s_ui.quick_brightness_percent ? s_ui.quick_brightness_percent : 85U, false, true);
    set_quick_volume_value(s_ui.quick_volume_percent, false, true);
    quick_level_tile_update(QUICK_LEVEL_PHONE_VOLUME, s_ui.quick_phone_volume_percent);
}

static void quick_panel_y_anim_cb(void *var, int32_t value)
{
    lv_obj_set_y((lv_obj_t *)var, value);
}

void quick_panel_stop_settle_anim(void)
{
    if (s_ui.quick_panel) {
        lv_anim_delete(s_ui.quick_panel, quick_panel_y_anim_cb);
    }
    UI_SET_FLAG(QUICK_PANEL_SETTLING, false);
}

static void quick_panel_settle_anim_completed_cb(lv_anim_t *anim)
{
    (void)anim;
    set_quick_panel_open(UI_FLAG(QUICK_PANEL_ANIMATION_TARGET_OPEN));
}

int32_t quick_pull_open_threshold(void)
{
    return clamp_i32(s_ui.height / 3, QUICK_PULL_OPEN_DY, s_ui.height / 2);
}

void quick_panel_animate_to_open_state(bool open)
{
    if (!s_ui.quick_panel) {
        set_quick_panel_open(open);
        return;
    }

    const int32_t target_y = open ? 0 : -s_ui.height;
    const int32_t current_y = lv_obj_get_y(s_ui.quick_panel);
    if (current_y == target_y) {
        set_quick_panel_open(open);
        return;
    }

    lv_anim_delete(s_ui.quick_panel, quick_panel_y_anim_cb);
    UI_SET_FLAG(QUICK_PANEL_OPEN, open);
    UI_SET_FLAG(QUICK_PANEL_INTERACTIVE, false);
    UI_SET_FLAG(QUICK_PANEL_SETTLING, true);
    UI_SET_FLAG(QUICK_PANEL_ANIMATION_TARGET_OPEN, open);
    s_ui.quick_pull_drag_dy = 0;
    s_ui.return_swipe_drag_dy = 0;
    UI_SET_FLAG(RETURN_SWIPE_TRACKING, false);
    UI_SET_FLAG(RETURN_SWIPE_CANCELLED, false);
    set_obj_hidden(s_ui.quick_panel, false);
    set_obj_hidden(s_ui.quick_pull_zone, true);
    lv_obj_move_foreground(s_ui.quick_panel);

    lv_anim_t anim;
    lv_anim_init(&anim);
    lv_anim_set_var(&anim, s_ui.quick_panel);
    lv_anim_set_values(&anim, current_y, target_y);
    lv_anim_set_duration(&anim, QUICK_PANEL_SETTLE_MS);
    lv_anim_set_path_cb(&anim, lv_anim_path_ease_out);
    lv_anim_set_exec_cb(&anim, quick_panel_y_anim_cb);
    lv_anim_set_completed_cb(&anim, quick_panel_settle_anim_completed_cb);
    lv_anim_start(&anim);
}

static void quick_connecting_spinner_anim_cb(void *obj, int32_t angle)
{
    lv_obj_set_style_transform_rotation((lv_obj_t *)obj, angle, LV_PART_MAIN);
}

static void quick_toast_stop_connecting(void)
{
    if (!s_ui.quick_connecting_toast_active) {
        return;
    }
    if (s_ui.quick_toast_rotate_icon) {
        lv_anim_delete(s_ui.quick_toast_rotate_icon, quick_connecting_spinner_anim_cb);
        lv_obj_set_style_transform_rotation(s_ui.quick_toast_rotate_icon, 0, LV_PART_MAIN);
    }
    s_ui.quick_connecting_toast_active = false;
}

void quick_toast_cancel(void)
{
    quick_toast_stop_connecting();
    if (s_ui.quick_toast_timer) {
        lv_timer_delete(s_ui.quick_toast_timer);
        s_ui.quick_toast_timer = NULL;
    }
}

static void quick_toast_apply_normal_style(void)
{
    if (!s_ui.quick_toast || !s_ui.quick_toast_text) {
        return;
    }

    const int32_t toast_w = s_ui.width < 150 ? s_ui.width - 24 : 126;
    const int32_t toast_h = 28;
    lv_obj_set_pos(s_ui.quick_toast, (s_ui.width - toast_w) / 2, s_ui.height - toast_h - 18);
    lv_obj_set_size(s_ui.quick_toast, toast_w, toast_h);
    lv_obj_set_style_radius(s_ui.quick_toast, 6, LV_PART_MAIN);
    lv_obj_set_style_bg_color(s_ui.quick_toast, COLOR_PANEL_ALT, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(s_ui.quick_toast, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_pad_all(s_ui.quick_toast, 0, LV_PART_MAIN);
    lv_obj_clear_flag(s_ui.quick_toast, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_set_pos(s_ui.quick_toast_text, 4, (toast_h - (int32_t)settings_zh_16.line_height) / 2);
    lv_obj_set_size(s_ui.quick_toast_text, toast_w - 8, settings_zh_16.line_height);
    lv_obj_set_style_text_color(s_ui.quick_toast_text, COLOR_ACCENT, LV_PART_MAIN);
    lv_obj_set_style_text_font(s_ui.quick_toast_text, &settings_zh_16, LV_PART_MAIN);
    lv_obj_set_style_text_align(s_ui.quick_toast_text, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
    set_obj_hidden(s_ui.quick_toast_text, false);
    set_obj_hidden(s_ui.quick_toast_rotate_title, true);
    set_obj_hidden(s_ui.quick_toast_rotate_icon, true);
    set_obj_hidden(s_ui.quick_toast_rotate_countdown, true);
}

static void quick_toast_timer_cb(lv_timer_t *timer)
{
    (void)timer;
    set_obj_hidden(s_ui.quick_toast, true);
    UI_SET_FLAG(QUICK_ROTATE_TOAST_ACTIVE, false);
    s_ui.quick_toast_timer = NULL;
}

/* 单次定时器由 LVGL 回收，先解除引用再创建结果提示的定时器。 */
static void quick_toast_connecting_timeout_cb(lv_timer_t *timer)
{
    (void)timer;
    s_ui.quick_toast_timer = NULL;
    ESP_LOGI(TAG, "[ble-ui] connection result: source=%s result=failed reason=timeout",
             s_ui.quick_connecting_toast_source == SETTINGS_BLE_SOURCE_CONTROLLER ? "controller" : "BMS");
    quick_toast_show_text(ui_t("连接失败", "Connection failed"));
}

static void quick_rotate_toast_set_countdown(void)
{
    if (!s_ui.quick_toast_rotate_countdown) {
        return;
    }
    label_set_text_fmt_if_changed(s_ui.quick_toast_rotate_countdown,
                                  "%us",
                                  (unsigned int)s_ui.quick_rotate_toast_remaining_s);
}

static void quick_rotate_toast_timer_cb(lv_timer_t *timer)
{
    (void)timer;
    if (s_ui.quick_rotate_toast_remaining_s > 1U) {
        --s_ui.quick_rotate_toast_remaining_s;
        quick_rotate_toast_set_countdown();
        return;
    }

    s_ui.quick_rotate_toast_remaining_s = 0;
    set_obj_hidden(s_ui.quick_toast, true);
    UI_SET_FLAG(QUICK_ROTATE_TOAST_ACTIVE, false);
    s_ui.quick_toast_timer = NULL;
}

void quick_toast_show_text(const char *text)
{
    if (!s_ui.quick_toast || !s_ui.quick_toast_text) {
        return;
    }

    UI_SET_FLAG(QUICK_ROTATE_TOAST_ACTIVE, false);
    quick_toast_apply_normal_style();
    label_set_text_if_changed(s_ui.quick_toast_text, text ? text : "");
    set_obj_hidden(s_ui.quick_toast, false);
    lv_obj_move_foreground(s_ui.quick_toast);

    quick_toast_cancel();
    s_ui.quick_toast_timer = lv_timer_create(quick_toast_timer_cb, QUICK_TOAST_MS, NULL);
    if (s_ui.quick_toast_timer) {
        lv_timer_set_repeat_count(s_ui.quick_toast_timer, 1);
    }
}

void quick_toast_update_connection(const esp_bms_dashboard_snapshot_t *previous,
                                   const esp_bms_dashboard_snapshot_t *snapshot,
                                   bool had_previous)
{
    if (!s_ui.quick_connecting_toast_active || !had_previous) {
        return;
    }
    /* 固定本次请求的来源，之后切换设置页面不会串到另一设备的结果。 */
    const bool controller = s_ui.quick_connecting_toast_source == SETTINGS_BLE_SOURCE_CONTROLLER;
    const bool was_online = controller ? SNAPSHOT_FLAG(previous, CONTROLLER_ONLINE)
                                       : SNAPSHOT_FLAG(previous, BMS_ONLINE);
    const bool online = controller ? SNAPSHOT_FLAG(snapshot, CONTROLLER_ONLINE)
                                   : SNAPSHOT_FLAG(snapshot, BMS_ONLINE);
    if (!was_online && online) {
        ESP_LOGI(TAG, "[ble-ui] connection result: source=%s result=success reason=online",
                 controller ? "controller" : "BMS");
        quick_toast_show_text(ui_t("连接成功", "Connected"));
    } else if (!controller && !online &&
               strcmp(previous->bms_info_text, snapshot->bms_info_text) != 0 &&
               (strstr(snapshot->bms_info_text, "FAIL") ||
                strstr(snapshot->bms_info_text, "ERR") ||
                strstr(snapshot->bms_info_text, "TIMEOUT") ||
                strncmp(snapshot->bms_info_text, "BMS NO ", 7) == 0)) {
        ESP_LOGI(TAG, "[ble-ui] connection result: source=BMS result=failed reason=%s",
                 snapshot->bms_info_text);
        quick_toast_show_text(ui_t("连接失败", "Connection failed"));
    }
}

void quick_toast_show_connecting(settings_ble_source_t source)
{
    if (!s_ui.quick_toast || !s_ui.quick_toast_text || !s_ui.quick_toast_rotate_icon) {
        return;
    }

    quick_toast_cancel();
    s_ui.quick_connecting_toast_source = (uint8_t)source;
    UI_SET_FLAG(QUICK_ROTATE_TOAST_ACTIVE, false);

    const int32_t toast_w = s_ui.width < 150 ? s_ui.width - 24 : 126;
    const int32_t toast_h = 36;
    lv_obj_set_pos(s_ui.quick_toast, (s_ui.width - toast_w) / 2, s_ui.height - toast_h - 18);
    lv_obj_set_size(s_ui.quick_toast, toast_w, toast_h);
    lv_obj_set_style_radius(s_ui.quick_toast, 6, LV_PART_MAIN);
    lv_obj_set_style_bg_color(s_ui.quick_toast, COLOR_PANEL_ALT, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(s_ui.quick_toast, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_pad_all(s_ui.quick_toast, 0, LV_PART_MAIN);
    lv_obj_clear_flag(s_ui.quick_toast, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_set_pos(s_ui.quick_toast_rotate_icon, 8, 6);
    lv_obj_set_size(s_ui.quick_toast_rotate_icon, 24, 24);
    lv_obj_set_style_transform_pivot_x(s_ui.quick_toast_rotate_icon, lv_pct(50), LV_PART_MAIN);
    lv_obj_set_style_transform_pivot_y(s_ui.quick_toast_rotate_icon, lv_pct(50), LV_PART_MAIN);
    lv_obj_set_style_text_color(s_ui.quick_toast_rotate_icon, COLOR_ACCENT, LV_PART_MAIN);
    lv_obj_set_style_text_font(s_ui.quick_toast_rotate_icon, &lv_font_montserrat_24, LV_PART_MAIN);
    lv_obj_set_style_text_align(s_ui.quick_toast_rotate_icon, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
    label_set_text_if_changed(s_ui.quick_toast_rotate_icon, LV_SYMBOL_LOOP);

    lv_obj_set_pos(s_ui.quick_toast_text, 34, (toast_h - (int32_t)settings_zh_16.line_height) / 2);
    lv_obj_set_size(s_ui.quick_toast_text, toast_w - 40, settings_zh_16.line_height);
    lv_obj_set_style_text_color(s_ui.quick_toast_text, COLOR_ACCENT, LV_PART_MAIN);
    lv_obj_set_style_text_font(s_ui.quick_toast_text, &settings_zh_16, LV_PART_MAIN);
    lv_obj_set_style_text_align(s_ui.quick_toast_text, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
    label_set_text_if_changed(s_ui.quick_toast_text, ui_t("连接...", "Connecting..."));

    set_obj_hidden(s_ui.quick_toast_rotate_title, true);
    set_obj_hidden(s_ui.quick_toast_rotate_countdown, true);
    set_obj_hidden(s_ui.quick_toast_rotate_icon, false);
    set_obj_hidden(s_ui.quick_toast_text, false);
    set_obj_hidden(s_ui.quick_toast, false);
    lv_obj_move_foreground(s_ui.quick_toast);

    lv_anim_t anim;
    lv_anim_init(&anim);
    lv_anim_set_var(&anim, s_ui.quick_toast_rotate_icon);
    lv_anim_set_values(&anim, 0, 3600);
    lv_anim_set_duration(&anim, 850);
    lv_anim_set_path_cb(&anim, lv_anim_path_linear);
    lv_anim_set_exec_cb(&anim, quick_connecting_spinner_anim_cb);
    lv_anim_set_repeat_count(&anim, LV_ANIM_REPEAT_INFINITE);
    s_ui.quick_connecting_toast_active = true;
    lv_anim_start(&anim);

    /* 控制器快照没有失败阶段，等待窗口结束后明确显示失败。 */
    s_ui.quick_toast_timer = lv_timer_create(quick_toast_connecting_timeout_cb,
                                             QUICK_TOAST_CONNECTING_TIMEOUT_MS,
                                             NULL);
    if (s_ui.quick_toast_timer) {
        lv_timer_set_repeat_count(s_ui.quick_toast_timer, 1);
    }
}

void quick_rotate_toast_show(void)
{
    if (!s_ui.quick_toast ||
        !s_ui.quick_toast_rotate_title ||
        !s_ui.quick_toast_rotate_icon ||
        !s_ui.quick_toast_rotate_countdown) {
        return;
    }

    const int32_t shortest = s_ui.width < s_ui.height ? s_ui.width : s_ui.height;
    int32_t toast_size = clamp_i32(shortest / 3, 72, 92);
    if (toast_size > shortest - 24) {
        toast_size = shortest - 24;
    }
    if (toast_size < 60) {
        toast_size = 60;
    }

    UI_SET_FLAG(QUICK_ROTATE_TOAST_ACTIVE, true);
    lv_obj_set_pos(s_ui.quick_toast, (s_ui.width - toast_size) / 2, (s_ui.height - toast_size) / 2);
    lv_obj_set_size(s_ui.quick_toast, toast_size, toast_size);
    lv_obj_set_style_radius(s_ui.quick_toast, 8, LV_PART_MAIN);
    lv_obj_set_style_bg_color(s_ui.quick_toast, COLOR_PANEL_ALT, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(s_ui.quick_toast, LV_OPA_70, LV_PART_MAIN);
    lv_obj_set_style_pad_all(s_ui.quick_toast, 0, LV_PART_MAIN);
    lv_obj_add_flag(s_ui.quick_toast, LV_OBJ_FLAG_CLICKABLE);

    const int32_t title_h = settings_zh_13.line_height;
    const int32_t icon_h = lv_font_montserrat_24.line_height;
    const int32_t countdown_h = lv_font_montserrat_14.line_height;
    const int32_t gap = 2;
    const int32_t content_h = title_h + icon_h + countdown_h + (gap * 2);
    int32_t y = (toast_size - content_h) / 2;
    if (y < 4) {
        y = 4;
    }

    lv_obj_set_pos(s_ui.quick_toast_rotate_title, 4, y);
    lv_obj_set_size(s_ui.quick_toast_rotate_title, toast_size - 8, title_h);
    lv_obj_set_style_text_color(s_ui.quick_toast_rotate_title, COLOR_TEXT, LV_PART_MAIN);
    lv_obj_set_style_text_font(s_ui.quick_toast_rotate_title, &settings_zh_13, LV_PART_MAIN);
    lv_obj_set_style_text_align(s_ui.quick_toast_rotate_title, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
    label_set_text_if_changed(s_ui.quick_toast_rotate_title,
                              ui_t(QUICK_ROTATE_TOAST_TITLE, "Auto-saved"));

    y += title_h + gap;
    lv_obj_set_pos(s_ui.quick_toast_rotate_icon, 0, y);
    lv_obj_set_size(s_ui.quick_toast_rotate_icon, toast_size, icon_h);
    lv_obj_set_style_text_color(s_ui.quick_toast_rotate_icon, COLOR_ACCENT, LV_PART_MAIN);
    lv_obj_set_style_text_font(s_ui.quick_toast_rotate_icon, &lv_font_montserrat_24, LV_PART_MAIN);
    lv_obj_set_style_text_align(s_ui.quick_toast_rotate_icon, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
    label_set_text_if_changed(s_ui.quick_toast_rotate_icon, LV_SYMBOL_LOOP);

    y += icon_h + gap;
    lv_obj_set_pos(s_ui.quick_toast_rotate_countdown, 0, y);
    lv_obj_set_size(s_ui.quick_toast_rotate_countdown, toast_size, countdown_h);
    lv_obj_set_style_text_color(s_ui.quick_toast_rotate_countdown, COLOR_MUTED, LV_PART_MAIN);
    lv_obj_set_style_text_font(s_ui.quick_toast_rotate_countdown, &lv_font_montserrat_14, LV_PART_MAIN);
    lv_obj_set_style_text_align(s_ui.quick_toast_rotate_countdown, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
    s_ui.quick_rotate_toast_remaining_s =
        (uint8_t)(ESP_BMS_LVGL_ROTATE_SAVE_DELAY_MS / QUICK_ROTATE_TOAST_TICK_MS);
    quick_rotate_toast_set_countdown();

    set_obj_hidden(s_ui.quick_toast_text, true);
    set_obj_hidden(s_ui.quick_toast_rotate_title, false);
    set_obj_hidden(s_ui.quick_toast_rotate_icon, false);
    set_obj_hidden(s_ui.quick_toast_rotate_countdown, false);
    set_obj_hidden(s_ui.quick_toast, false);
    lv_obj_move_foreground(s_ui.quick_toast);

    quick_toast_cancel();
    s_ui.quick_toast_timer = lv_timer_create(quick_rotate_toast_timer_cb,
                                             QUICK_ROTATE_TOAST_TICK_MS,
                                             NULL);
    if (s_ui.quick_toast_timer) {
        lv_timer_set_repeat_count(s_ui.quick_toast_timer,
                                  s_ui.quick_rotate_toast_remaining_s);
    }
}

static void quick_panel_set_brightness_preview(bool active)
{
    if (!s_ui.quick_panel || s_ui.quick_brightness_preview == active) {
        return;
    }
    s_ui.quick_brightness_preview = active;
    lv_obj_set_style_bg_opa(s_ui.quick_panel, active ? LV_OPA_TRANSP : LV_OPA_COVER, LV_PART_MAIN);
    const lv_opa_t button_opacity = active ? LV_OPA_TRANSP : LV_OPA_COVER;
    lv_obj_set_style_opa(s_ui.quick_edit_button, button_opacity, LV_PART_MAIN);
    for (uint32_t index = 0; index < QUICK_PANEL_BUTTON_COUNT; ++index) {
        lv_obj_set_style_opa(s_ui.quick_panel_items[index], button_opacity, LV_PART_MAIN);
    }
}

void set_quick_panel_open(bool open)
{
    quick_panel_stop_settle_anim();
    UI_SET_FLAG(QUICK_PANEL_OPEN, open);
    UI_SET_FLAG(QUICK_PANEL_INTERACTIVE, open);
    UI_SET_FLAG(QUICK_PANEL_ANIMATION_TARGET_OPEN, open);
    s_ui.quick_pull_drag_dy = 0;
    s_ui.return_swipe_drag_dy = 0;
    if (!open) {
        quick_panel_set_brightness_preview(false);
        if (s_ui.quick_level_drag_tile) {
            const quick_level_kind_t kind = s_ui.quick_level_drag_tile == s_ui.quick_volume_tile ?
                                               QUICK_LEVEL_PHONE_VOLUME : QUICK_LEVEL_BRIGHTNESS;
            s_ui.quick_level_drag_tile = NULL;
            quick_level_queue_value(kind, quick_level_current_value(kind), true);
        }
        s_ui.quick_drag_obj = NULL;
        UI_SET_FLAG(QUICK_DRAG_MOVED, false);
        UI_SET_FLAG(QUICK_LONG_TRIGGERED, false);
        UI_SET_FLAG(QUICK_LEVEL_OVERLAY_ACTIVE, false);
        UI_SET_FLAG(QUICK_LEVEL_OVERLAY_DRAGGED, false);
        quick_toast_cancel();
        UI_SET_FLAG(QUICK_ROTATE_TOAST_ACTIVE, false);
        set_obj_hidden(s_ui.quick_toast, true);
        set_quick_edit_mode(false);
        set_obj_hidden(s_ui.quick_level_overlay, true);
    }
    if (s_ui.quick_panel) {
        lv_obj_set_y(s_ui.quick_panel, 0);
    }
    set_obj_hidden(s_ui.quick_panel, !open);

    const bool settings_visible = s_ui.settings_page &&
                                  !lv_obj_has_flag(s_ui.settings_page, LV_OBJ_FLAG_HIDDEN);
    set_obj_hidden(s_ui.quick_pull_zone, open || settings_visible);
    if (open) {
        lv_obj_move_foreground(s_ui.quick_panel);
    } else if (!settings_visible && s_ui.quick_pull_zone) {
        lv_obj_move_foreground(s_ui.quick_pull_zone);
    }
}

void set_quick_edit_mode(bool edit_mode)
{
    const bool changed = UI_FLAG(QUICK_EDIT_MODE) != edit_mode;
    UI_SET_FLAG(QUICK_EDIT_MODE, edit_mode);
    if (s_ui.quick_edit_icon) {
        lv_obj_set_style_text_color(s_ui.quick_edit_icon, edit_mode ? COLOR_SOC : COLOR_MUTED, LV_PART_MAIN);
    }
    if (s_ui.quick_edit_button) {
        lv_obj_set_style_border_width(s_ui.quick_edit_button, edit_mode ? 1 : 0, LV_PART_MAIN);
        lv_obj_set_style_border_color(s_ui.quick_edit_button, COLOR_SOC, LV_PART_MAIN);
        lv_obj_set_style_border_opa(s_ui.quick_edit_button, LV_OPA_COVER, LV_PART_MAIN);
    }
    if (changed && edit_mode) {
        quick_toast_show_text(ui_t(QUICK_TOAST_SORT_HINT, "Drag to reorder"));
    }
}

void quick_edit_event_cb(lv_event_t *event)
{
    const lv_event_code_t code = lv_event_get_code(event);
    if (code == LV_EVENT_PRESSED) {
        UI_SET_FLAG(QUICK_LONG_TRIGGERED, false);
        quick_edit_set_pressed(true);
    } else if (code == LV_EVENT_LONG_PRESSED) {
        quick_toast_show_text(ui_t(QUICK_TOAST_SORT_HINT, "Drag to reorder"));
        UI_SET_FLAG(QUICK_LONG_TRIGGERED, true);
        lv_indev_wait_release(lv_indev_active());
    } else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        quick_edit_set_pressed(false);
        if (code == LV_EVENT_PRESS_LOST) {
            UI_SET_FLAG(QUICK_LONG_TRIGGERED, false);
        }
    } else if (code == LV_EVENT_CLICKED) {
        if (UI_FLAG(QUICK_LONG_TRIGGERED)) {
            UI_SET_FLAG(QUICK_LONG_TRIGGERED, false);
            return;
        }
        set_quick_edit_mode(!UI_FLAG(QUICK_EDIT_MODE));
    }
}

static uint32_t quick_panel_item_index(const quick_panel_item_t *item)
{
    if (!item || item < QUICK_PANEL_ITEMS ||
        item >= QUICK_PANEL_ITEMS + QUICK_PANEL_BUTTON_COUNT) {
        return QUICK_PANEL_BUTTON_COUNT;
    }
    return (uint32_t)(item - QUICK_PANEL_ITEMS);
}

static lv_color_t quick_icon_color(bool active)
{
    return active ? COLOR_SOC : COLOR_TEXT;
}

static bool quick_item_is_toggle(const quick_panel_item_t *item)
{
    return item->kind == QUICK_ITEM_BLUETOOTH || item->kind == QUICK_ITEM_HOTSPOT;
}

static int32_t quick_control_corner_radius(int32_t w, int32_t h)
{
    return clamp_i32((w < h ? w : h) / 3, 1, 28);
}

static void quick_icon_tree_set_color(lv_obj_t *obj, lv_color_t color)
{
    if (!obj) {
        return;
    }
    const uint32_t child_count = lv_obj_get_child_count(obj);
    if (lv_obj_check_type(obj, &lv_label_class)) {
        lv_obj_set_style_text_color(obj, color, LV_PART_MAIN);
        lv_obj_set_style_bg_opa(obj, LV_OPA_TRANSP, LV_PART_MAIN);
    } else if (child_count == 0) {
        lv_obj_set_style_bg_color(obj, color, LV_PART_MAIN);
        lv_obj_set_style_border_color(obj, color, LV_PART_MAIN);
    }
    for (uint32_t i = 0; i < child_count; ++i) {
        quick_icon_tree_set_color(lv_obj_get_child(obj, (int32_t)i), color);
    }
}

static void quick_bluetooth_icon_set_active(lv_obj_t *icon, bool active)
{
    if (!icon) {
        return;
    }
    lv_obj_set_style_bg_opa(icon, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_text_color(icon, active ? COLOR_BG : COLOR_TEXT, LV_PART_MAIN);
}

static void quick_hotspot_icon_set_active(lv_obj_t *icon, bool active)
{
    if (!icon) {
        return;
    }
    lv_obj_set_style_bg_opa(icon, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_text_color(icon, active ? COLOR_BG : COLOR_TEXT, LV_PART_MAIN);
}

static settings_detail_id_t quick_panel_item_detail_id(const quick_panel_item_t *item)
{
    if (!item) {
        return SETTINGS_DETAIL_NONE;
    }
    switch (item->kind) {
    case QUICK_ITEM_BLUETOOTH:
        return SETTINGS_DETAIL_BLUETOOTH;
    case QUICK_ITEM_HOTSPOT:
        return SETTINGS_DETAIL_HOTSPOT;
#if ESP_BMS_FEATURE_GPS
    case QUICK_ITEM_SPEED:
        return SETTINGS_DETAIL_GPS;
#endif
    case QUICK_ITEM_ROTATE:
#if !ESP_BMS_FEATURE_GPS
    case QUICK_ITEM_SPEED:
#endif
    case QUICK_ITEM_SETTINGS:
    case QUICK_ITEM_LOCK:
    default:
        return SETTINGS_DETAIL_NONE;
    }
}

static void quick_panel_item_apply_active(uint32_t index, bool active)
{
    if (index >= QUICK_PANEL_BUTTON_COUNT) {
        return;
    }

    const quick_panel_item_t *item = &QUICK_PANEL_ITEMS[index];
    ui_flag_set(&s_ui.quick_panel_item_active_flags, index, active);
    if (s_ui.quick_panel_items[index]) {
        lv_obj_set_style_bg_color(s_ui.quick_panel_items[index],
                                  active && quick_item_is_toggle(item) ? COLOR_ACCENT : COLOR_PANEL_ALT,
                                  LV_PART_MAIN);
    }
    if (item->kind == QUICK_ITEM_BLUETOOTH) {
        quick_bluetooth_icon_set_active(s_ui.quick_panel_item_icons[index], active);
    } else if (item->kind == QUICK_ITEM_HOTSPOT) {
        quick_hotspot_icon_set_active(s_ui.quick_panel_item_icons[index], active);
    } else {
        quick_icon_tree_set_color(s_ui.quick_panel_item_icons[index], quick_icon_color(active));
    }
    if (s_ui.quick_panel_item_icons[index]) {
        lv_obj_set_style_opa(s_ui.quick_panel_item_icons[index], LV_OPA_COVER, LV_PART_MAIN);
    }
}


static void quick_lock_icon_recenter(lv_obj_t *icon, int32_t content_w, int32_t content_h)
{
    if (!icon) {
        return;
    }
    lv_obj_set_pos(icon,
                   (content_w - QUICK_LOCK_ICON_W) / 2,
                   (content_h - QUICK_LOCK_ICON_H) / 2);
    lv_obj_set_size(icon, QUICK_LOCK_ICON_W, QUICK_LOCK_ICON_H);
}

static int32_t quick_tile_pressed_extent(int32_t extent, bool pressed)
{
    const int32_t inset = pressed ? QUICK_TILE_PRESS_INSET : 0;
    const int32_t min_size = (2 * QUICK_TILE_PRESS_INSET) + 1;
    return extent > min_size ? extent - (2 * inset) : extent;
}

static void quick_tile_apply_press_inset(lv_obj_t *obj, const quick_tile_rect_t *rect, bool pressed)
{
    if (!obj || !rect) {
        return;
    }

    const int32_t inset = pressed ? QUICK_TILE_PRESS_INSET : 0;
    lv_obj_set_pos(obj, rect->x + inset, rect->y + inset);
    lv_obj_set_size(obj, quick_tile_pressed_extent(rect->w, pressed),
                    quick_tile_pressed_extent(rect->h, pressed));
}

int32_t quick_edit_button_size(void)
{
    return settings_uses_s3_layout() ? QUICK_EDIT_BUTTON_SIZE_S3 : QUICK_EDIT_BUTTON_SIZE;
}

const lv_font_t *quick_edit_icon_font(void)
{
    return settings_uses_s3_layout() ? &lv_font_montserrat_24 : &lv_font_montserrat_14;
}

static void quick_edit_set_pressed(bool pressed)
{
    const int32_t button_size = quick_edit_button_size();
    const quick_tile_rect_t rect = {
        .x = s_ui.width - button_size - 8,
        .y = 8,
        .w = button_size,
        .h = button_size,
    };
    quick_tile_apply_press_inset(s_ui.quick_edit_button, &rect, pressed);
    const int32_t extent = quick_tile_pressed_extent(button_size, pressed);
    const int32_t icon_extent = extent - 8;
    quick_symbol_icon_recenter(s_ui.quick_edit_icon,
                               icon_extent,
                               icon_extent,
                               LV_SYMBOL_EDIT,
                               quick_edit_icon_font());
}

static const lv_font_t *quick_panel_item_icon_font(const quick_panel_item_t *item)
{
    if (!item) {
        return &lv_font_montserrat_24;
    }
    if (item->kind == QUICK_ITEM_BLUETOOTH) {
        return &bluetoothon;
    }
    if (item->hotspot_icon) {
        return &wlanJZ;
    }
    return &lv_font_montserrat_24;
}

static const char *quick_panel_item_icon_symbol(const quick_panel_item_t *item)
{
    if (!item) {
        return "";
    }
    if (item->hotspot_icon) {
        return QUICK_HOTSPOT_SYMBOL;
    }
    return item->icon ? item->icon : "";
}

static void quick_panel_item_recenter_icon(uint32_t index, bool pressed)
{
    if (index >= QUICK_PANEL_BUTTON_COUNT) {
        return;
    }

    quick_panel_layout_t *layout = quick_layout_ensure_current();
    const quick_tile_rect_t *rect = &layout->items[index];
    const int32_t w = quick_tile_pressed_extent(rect->w, pressed);
    const int32_t h = quick_tile_pressed_extent(rect->h, pressed);
    const quick_panel_item_t *item = &QUICK_PANEL_ITEMS[index];
    if (item->kind == QUICK_ITEM_LOCK) {
        quick_lock_icon_recenter(s_ui.quick_panel_item_icons[index], w - 8, h - 8);
        return;
    }
    quick_symbol_icon_recenter(s_ui.quick_panel_item_icons[index],
                               w - 8,
                               h - 8,
                               quick_panel_item_icon_symbol(item),
                               quick_panel_item_icon_font(item));
}

static void quick_panel_item_set_pressed(uint32_t index, bool pressed)
{
    if (index >= QUICK_PANEL_BUTTON_COUNT) {
        return;
    }
    quick_panel_layout_t *layout = quick_layout_ensure_current();
    quick_tile_apply_press_inset(s_ui.quick_panel_items[index], &layout->items[index], pressed);
    quick_panel_item_recenter_icon(index, pressed);
}

static void quick_tile_set_scale(lv_obj_t *obj, int32_t scale)
{
    if (!obj) {
        return;
    }
    const bool active = scale != QUICK_TILE_SCALE_NORMAL;
    lv_obj_set_style_border_width(obj, active ? 1 : 0, LV_PART_MAIN);
    lv_obj_set_style_border_color(obj,
                                  scale == QUICK_TILE_SCALE_LONG ? COLOR_ACCENT : COLOR_MUTED,
                                  LV_PART_MAIN);
    lv_obj_set_style_border_opa(obj, active ? LV_OPA_COVER : LV_OPA_TRANSP, LV_PART_MAIN);
}

static void quick_drag_begin(lv_obj_t *obj, quick_drag_target_kind_t target_kind, uint8_t target_index)
{
    if (!obj || !get_active_pointer(&s_ui.quick_drag_start)) {
        return;
    }
    s_ui.quick_drag_obj = obj;
    s_ui.quick_drag_obj_x = lv_obj_get_x(obj);
    s_ui.quick_drag_obj_y = lv_obj_get_y(obj);
    s_ui.quick_drag_target_kind = target_kind;
    s_ui.quick_drag_target_index = target_index;
    UI_SET_FLAG(QUICK_DRAG_MOVED, false);
    quick_obj_stop_reorder_anim(obj);
    lv_obj_move_foreground(obj);
}

static void quick_drag_update(void)
{
    if (!s_ui.quick_drag_obj) {
        return;
    }
    lv_point_t point = { 0 };
    if (!get_active_pointer(&point)) {
        return;
    }
    const int32_t dx = point.x - s_ui.quick_drag_start.x;
    const int32_t dy = point.y - s_ui.quick_drag_start.y;
    if (abs_i32(dx) > 3 || abs_i32(dy) > 3) {
        UI_SET_FLAG(QUICK_DRAG_MOVED, true);
    }
    const int32_t max_x = s_ui.width - lv_obj_get_width(s_ui.quick_drag_obj);
    const int32_t max_y = s_ui.height - lv_obj_get_height(s_ui.quick_drag_obj);
    lv_obj_set_pos(s_ui.quick_drag_obj,
                   clamp_i32(s_ui.quick_drag_obj_x + dx, 0, max_x),
                   clamp_i32(s_ui.quick_drag_obj_y + dy, 0, max_y));
    (void)quick_layout_update_drag_sort();
}

static bool quick_drag_end(void)
{
    const bool moved = UI_FLAG(QUICK_DRAG_MOVED);
    quick_layout_commit_drag_sort();
    s_ui.quick_drag_obj = NULL;
    s_ui.quick_drag_target_kind = QUICK_DRAG_TARGET_NONE;
    s_ui.quick_drag_target_index = 0;
    UI_SET_FLAG(QUICK_DRAG_MOVED, false);
    return moved;
}

void quick_panel_item_event_cb(lv_event_t *event)
{
    const lv_event_code_t code = lv_event_get_code(event);
    if (process_return_swipe_event(code, false)) {
        return;
    }

    const quick_panel_item_t *item = (const quick_panel_item_t *)lv_event_get_user_data(event);
    if (!item) {
        return;
    }

    lv_obj_t *tile = (lv_obj_t *)lv_event_get_target(event);
    const uint32_t index = quick_panel_item_index(item);
    if (!UI_FLAG(QUICK_PANEL_INTERACTIVE)) {
        if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
            quick_panel_item_set_pressed(index, false);
            quick_tile_set_scale(tile, QUICK_TILE_SCALE_NORMAL);
        }
        return;
    }

    if (code == LV_EVENT_PRESSED) {
        UI_SET_FLAG(QUICK_LONG_TRIGGERED, false);
        if (UI_FLAG(QUICK_EDIT_MODE)) {
            quick_tile_set_scale(tile, QUICK_TILE_SCALE_PRESSED);
        } else {
            quick_panel_item_set_pressed(index, true);
        }
        return;
    }

    if (code == LV_EVENT_PRESSING && UI_FLAG(QUICK_EDIT_MODE)) {
        quick_drag_update();
        return;
    }

    if (code == LV_EVENT_LONG_PRESSED) {
        if (UI_FLAG(QUICK_EDIT_MODE)) {
            quick_tile_set_scale(tile, QUICK_TILE_SCALE_LONG);
            quick_drag_begin(tile, QUICK_DRAG_TARGET_ITEM, (uint8_t)index);
        } else {
            UI_SET_FLAG(QUICK_LONG_TRIGGERED, true);
            lv_indev_wait_release(lv_indev_active());
            if (quick_item_is_toggle(item)) {
                quick_panel_item_set_pressed(index, false);
                show_settings_view();
                settings_show_detail(quick_panel_item_detail_id(item));
            } else {
                quick_toast_show_text(ui_t(item->toast_text, item->toast_text_en));
            }
        }
        return;
    }

    if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        if (UI_FLAG(QUICK_EDIT_MODE)) {
            quick_tile_set_scale(tile, QUICK_TILE_SCALE_NORMAL);
            (void)quick_drag_end();
            return;
        }
        quick_panel_item_set_pressed(index, false);
        if (code == LV_EVENT_PRESS_LOST) {
            UI_SET_FLAG(QUICK_LONG_TRIGGERED, false);
        }
        return;
    }

    if (code == LV_EVENT_CLICKED) {
        if (UI_FLAG(QUICK_EDIT_MODE) || UI_FLAG(QUICK_LONG_TRIGGERED)) {
            UI_SET_FLAG(QUICK_LONG_TRIGGERED, false);
            return;
        }
        if (item->kind == QUICK_ITEM_LOCK) {
            screen_lock_enter();
            return;
        }
        if (item->kind == QUICK_ITEM_BLUETOOTH) {
            quick_connectivity_toggle(index);
            return;
        }
        if (item->kind == QUICK_ITEM_HOTSPOT) {
            quick_connectivity_toggle(index);
            return;
        }
        const settings_detail_id_t detail_id = quick_panel_item_detail_id(item);
        if (detail_id != SETTINGS_DETAIL_NONE) {
            show_settings_view();
            settings_show_detail(detail_id);
            return;
        }
        const bool close_panel = item->click_action == ESP_BMS_LVGL_ACTION_ROTATE_DISPLAY ||
                                 item->click_action == ESP_BMS_LVGL_ACTION_SHOW_SETTINGS ||
                                 item->click_action == ESP_BMS_LVGL_ACTION_SHOW_DASHBOARD;
        perform_ui_action(item->click_action, close_panel);
    }
}

static uint32_t quick_first_utf8_codepoint(const char *text)
{
    if (!text || !text[0]) {
        return 0;
    }

    const uint8_t *bytes = (const uint8_t *)text;
    if ((bytes[0] & 0x80U) == 0U) {
        return bytes[0];
    }
    if ((bytes[0] & 0xe0U) == 0xc0U && bytes[1]) {
        return ((uint32_t)(bytes[0] & 0x1fU) << 6) |
               (uint32_t)(bytes[1] & 0x3fU);
    }
    if ((bytes[0] & 0xf0U) == 0xe0U && bytes[1] && bytes[2]) {
        return ((uint32_t)(bytes[0] & 0x0fU) << 12) |
               ((uint32_t)(bytes[1] & 0x3fU) << 6) |
               (uint32_t)(bytes[2] & 0x3fU);
    }
    if ((bytes[0] & 0xf8U) == 0xf0U && bytes[1] && bytes[2] && bytes[3]) {
        return ((uint32_t)(bytes[0] & 0x07U) << 18) |
               ((uint32_t)(bytes[1] & 0x3fU) << 12) |
               ((uint32_t)(bytes[2] & 0x3fU) << 6) |
               (uint32_t)(bytes[3] & 0x3fU);
    }
    return 0;
}

void quick_symbol_icon_recenter(lv_obj_t *icon,
                                       int32_t content_w,
                                       int32_t content_h,
                                       const char *symbol,
                                       const lv_font_t *font)
{
    if (!icon || !font) {
        return;
    }

    if (content_w < 1) {
        content_w = 1;
    }
    if (content_h < 1) {
        content_h = 1;
    }

    const int32_t label_w = content_w;
    const int32_t label_h = font->line_height;
    int32_t label_x = 0;
    int32_t label_y = (content_h - label_h) / 2;

    const char *text = symbol ? symbol : lv_label_get_text(icon);
    const uint32_t letter = quick_first_utf8_codepoint(text);
    lv_font_glyph_dsc_t glyph = { 0 };
    if (letter != 0 && lv_font_get_glyph_dsc(font, &glyph, letter, 0) &&
        glyph.box_w > 0 && glyph.box_h > 0) {
        const int32_t glyph_top = (int32_t)font->line_height - (int32_t)font->base_line -
                                  (int32_t)glyph.box_h - (int32_t)glyph.ofs_y;
        if (font == &bluetoothon || font == &wlanJZ) {
            label_x = ((content_w - (int32_t)glyph.box_w) / 2) - (int32_t)glyph.ofs_x;
            label_y = ((content_h - (int32_t)glyph.box_h) / 2) - glyph_top;
            lv_obj_set_style_text_align(icon, LV_TEXT_ALIGN_LEFT, LV_PART_MAIN);
        } else {
            const int32_t glyph_center_x2 = label_w - (int32_t)glyph.adv_w +
                                            (2 * (int32_t)glyph.ofs_x) + (int32_t)glyph.box_w;
            const int32_t glyph_center_y2 = (2 * glyph_top) + (int32_t)glyph.box_h;
            label_x = (content_w - glyph_center_x2) / 2;
            label_y = (content_h - glyph_center_y2) / 2;
            lv_obj_set_style_text_align(icon, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
        }
    }

    lv_obj_set_pos(icon, label_x, label_y);
    lv_obj_set_size(icon, label_w, label_h);
}

lv_obj_t *quick_symbol_icon(lv_obj_t *parent,
                                   int32_t content_w,
                                   int32_t content_h,
                                   const char *symbol,
                                   const lv_font_t *font)
{
    if (!font) {
        return NULL;
    }

    lv_obj_t *icon_label = label(parent, 0, 0, content_w, font->line_height, font);
    lv_label_set_text(icon_label, symbol ? symbol : "");
    lv_obj_set_style_text_align(icon_label, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
    quick_symbol_icon_recenter(icon_label, content_w, content_h, symbol, font);
    lv_obj_set_style_bg_opa(icon_label, LV_OPA_TRANSP, LV_PART_MAIN);
    return icon_label;
}

static lv_obj_t *quick_bluetooth_icon(lv_obj_t *parent, int32_t w, int32_t h)
{
    const int32_t content_w = w - 8;
    const int32_t content_h = h - 8;
    lv_obj_t *icon = quick_symbol_icon(parent,
                                       content_w,
                                       content_h,
                                       QUICK_BLUETOOTH_SYMBOL,
                                       &bluetoothon);
    quick_bluetooth_icon_set_active(icon, false);
    return icon;
}

static lv_obj_t *quick_hotspot_icon(lv_obj_t *parent, int32_t w, int32_t h)
{
    const int32_t content_w = w - 8;
    const int32_t content_h = h - 8;
    lv_obj_t *icon = quick_symbol_icon(parent,
                                       content_w,
                                       content_h,
                                       QUICK_HOTSPOT_SYMBOL,
                                       &wlanJZ);
    quick_hotspot_icon_set_active(icon, false);
    return icon;
}

static lv_obj_t *quick_lock_icon(lv_obj_t *parent, int32_t w, int32_t h)
{
    lv_obj_t *icon = lv_obj_create(parent);
    clear_style(icon);
    lv_obj_set_style_bg_opa(icon, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_clear_flag(icon, LV_OBJ_FLAG_CLICKABLE);
    quick_lock_icon_recenter(icon, w - 8, h - 8);

    lv_obj_t *shackle = panel(icon, 6, 1, 12, 16, COLOR_TEXT);
    lv_obj_set_style_bg_opa(shackle, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(shackle, 3, LV_PART_MAIN);
    lv_obj_set_style_border_color(shackle, COLOR_TEXT, LV_PART_MAIN);
    lv_obj_set_style_border_side(shackle,
                                 LV_BORDER_SIDE_TOP | LV_BORDER_SIDE_LEFT | LV_BORDER_SIDE_RIGHT,
                                 LV_PART_MAIN);
    lv_obj_set_style_radius(shackle, 6, LV_PART_MAIN);
    lv_obj_set_style_pad_all(shackle, 0, LV_PART_MAIN);
    lv_obj_clear_flag(shackle, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t *body = panel(icon, 2, 12, 20, 14, COLOR_TEXT);
    lv_obj_set_style_radius(body, 3, LV_PART_MAIN);
    lv_obj_set_style_pad_all(body, 0, LV_PART_MAIN);
    lv_obj_clear_flag(body, LV_OBJ_FLAG_CLICKABLE);
    return icon;
}

lv_obj_t *quick_panel_tile(lv_obj_t *parent,
                                  int32_t x,
                                  int32_t y,
                                  int32_t w,
                                  int32_t h,
                                  uint32_t index,
                                  const quick_panel_item_t *item)
{
    lv_obj_t *box = panel(parent, x, y, w, h, COLOR_PANEL_ALT);
    const int32_t content_w = w - 8;
    const int32_t content_h = h - 8;
    lv_obj_set_style_radius(box, quick_control_corner_radius(w, h), LV_PART_MAIN);
    lv_obj_add_flag(box, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(box, quick_panel_item_event_cb, LV_EVENT_PRESSED, (void *)item);
    lv_obj_add_event_cb(box, quick_panel_item_event_cb, LV_EVENT_PRESSING, (void *)item);
    lv_obj_add_event_cb(box, quick_panel_item_event_cb, LV_EVENT_RELEASED, (void *)item);
    lv_obj_add_event_cb(box, quick_panel_item_event_cb, LV_EVENT_PRESS_LOST, (void *)item);
    lv_obj_add_event_cb(box, quick_panel_item_event_cb, LV_EVENT_LONG_PRESSED, (void *)item);
    lv_obj_add_event_cb(box, quick_panel_item_event_cb, LV_EVENT_CLICKED, (void *)item);

    if (item->kind == QUICK_ITEM_BLUETOOTH) {
        s_ui.quick_panel_item_icons[index] = quick_bluetooth_icon(box, w, h);
    } else if (item->hotspot_icon) {
        s_ui.quick_panel_item_icons[index] = quick_hotspot_icon(box, w, h);
    } else if (item->kind == QUICK_ITEM_LOCK) {
        s_ui.quick_panel_item_icons[index] = quick_lock_icon(box, w, h);
    } else {
        s_ui.quick_panel_item_icons[index] = quick_symbol_icon(box,
                                                               content_w,
                                                               content_h,
                                                               item->icon,
                                                               quick_panel_item_icon_font(item));
    }
    return box;
}

static bool quick_item_active_from_snapshot(const quick_panel_item_t *item,
                                            const esp_bms_dashboard_snapshot_t *snapshot)
{
    if (!item || !snapshot) {
        return false;
    }
    switch (item->kind) {
    case QUICK_ITEM_BLUETOOTH:
        return SNAPSHOT_FLAG(snapshot, BLUETOOTH_CONNECTED) ||
               snapshot->bluetooth_advertise_pending ||
               SNAPSHOT_FLAG(snapshot, BLUETOOTH_ADVERTISING) ||
               snapshot->bluetooth_pairing;
    case QUICK_ITEM_HOTSPOT:
        return SNAPSHOT_FLAG(snapshot, SETUP_AP_ENABLED) || snapshot->wifi == ESP_BMS_WIFI_SETUP_AP;
    case QUICK_ITEM_ROTATE:
    case QUICK_ITEM_SETTINGS:
    default:
        return false;
    }
}

static void quick_connectivity_timer_cancel(void)
{
    if (s_ui.quick_connectivity_timer) {
        lv_timer_delete(s_ui.quick_connectivity_timer);
        s_ui.quick_connectivity_timer = NULL;
    }
}

static void quick_connectivity_timer_start(uint32_t delay_ms)
{
    quick_connectivity_timer_cancel();
    s_ui.quick_connectivity_timer = lv_timer_create(quick_connectivity_timer_cb, delay_ms, NULL);
    if (s_ui.quick_connectivity_timer) {
        lv_timer_set_repeat_count(s_ui.quick_connectivity_timer, 1);
    } else {
        s_ui.quick_connectivity_pending_flags = 0U;
        s_ui.quick_connectivity_inflight_flags = 0U;
        s_ui.quick_connectivity_inflight_targets = 0U;
        update_quick_item_colors(&s_ui.last_snapshot);
    }
}

static void quick_connectivity_toggle(uint32_t index)
{
    if (index >= QUICK_PANEL_BUTTON_COUNT || !quick_item_is_toggle(&QUICK_PANEL_ITEMS[index])) {
        return;
    }

    const uint8_t mask = (uint8_t)(1U << index);
    const bool desired = !ui_flag_get(s_ui.quick_panel_item_active_flags, index);
    ui_flag_set(&s_ui.quick_panel_item_active_flags, index, desired);
    s_ui.quick_connectivity_pending_flags |= mask;
    quick_panel_item_apply_active(index, desired);
    quick_connectivity_timer_start(QUICK_CONNECTIVITY_DEBOUNCE_MS);
}

static void quick_connectivity_timer_cb(lv_timer_t *timer)
{
    (void)timer;
    s_ui.quick_connectivity_timer = NULL;

    const uint32_t now = lv_tick_get();
    if (s_ui.quick_connectivity_inflight_flags != 0U) {
        if ((uint32_t)(now - s_ui.quick_connectivity_inflight_since_ms) >= QUICK_CONNECTIVITY_TIMEOUT_MS) {
            const uint8_t inflight = s_ui.quick_connectivity_inflight_flags;
            s_ui.quick_connectivity_inflight_flags = 0U;
            s_ui.quick_connectivity_pending_flags &= (uint8_t)~inflight;
            s_ui.quick_connectivity_inflight_targets &= (uint8_t)~inflight;
            update_quick_item_colors(&s_ui.last_snapshot);
        } else {
            quick_connectivity_timer_start(QUICK_CONNECTIVITY_RETRY_MS);
            return;
        }
    }

    for (uint32_t index = 0; index < QUICK_PANEL_BUTTON_COUNT; ++index) {
        const uint8_t mask = (uint8_t)(1U << index);
        if ((s_ui.quick_connectivity_pending_flags & mask) == 0U) {
            continue;
        }

        const quick_panel_item_t *item = &QUICK_PANEL_ITEMS[index];
        const bool desired = ui_flag_get(s_ui.quick_panel_item_active_flags, index);
        const bool actual = quick_item_active_from_snapshot(item, &s_ui.last_snapshot);
        if (actual == desired) {
            s_ui.quick_connectivity_pending_flags &= (uint8_t)~mask;
            continue;
        }
        if (s_ui.pending_event.action != ESP_BMS_LVGL_ACTION_NONE) {
            quick_connectivity_timer_start(QUICK_CONNECTIVITY_RETRY_MS);
            return;
        }

        const esp_bms_lvgl_action_t action = item->kind == QUICK_ITEM_BLUETOOTH
                                                  ? ESP_BMS_LVGL_ACTION_TOGGLE_PHONE_BLUETOOTH
                                                  : ESP_BMS_LVGL_ACTION_ENABLE_WIFI_REPROVISIONING;
        s_ui.quick_connectivity_pending_flags &= (uint8_t)~mask;
        s_ui.quick_connectivity_inflight_flags = mask;
        ui_flag_set(&s_ui.quick_connectivity_inflight_targets, index, desired);
        s_ui.quick_connectivity_inflight_since_ms = now;
        queue_action(action);
        quick_connectivity_timer_start(QUICK_CONNECTIVITY_RETRY_MS);
        return;
    }

    update_quick_item_colors(&s_ui.last_snapshot);
    if (s_ui.quick_connectivity_pending_flags != 0U) {
        quick_connectivity_timer_start(1U);
    }
}

void quick_connectivity_restart_after_rebuild(void)
{
    if (s_ui.quick_connectivity_pending_flags != 0U ||
        s_ui.quick_connectivity_inflight_flags != 0U) {
        const uint32_t delay = s_ui.quick_connectivity_inflight_flags != 0U
                                   ? QUICK_CONNECTIVITY_RETRY_MS
                                   : QUICK_CONNECTIVITY_DEBOUNCE_MS;
        quick_connectivity_timer_start(delay);
    }
}

static void quick_phone_volume_show(uint8_t percent)
{
    if (s_ui.quick_phone_volume_percent == percent) {
        return;
    }
    s_ui.quick_phone_volume_percent = percent;
    label_set_text_if_changed(s_ui.quick_volume_icon, percent ? LV_SYMBOL_VOLUME_MID : LV_SYMBOL_MUTE);
    quick_level_tile_update(QUICK_LEVEL_PHONE_VOLUME, percent);
    quick_level_overlay_update(QUICK_LEVEL_PHONE_VOLUME, percent);
}

static void quick_phone_volume_sync(const esp_bms_dashboard_snapshot_t *snapshot)
{
    if (!snapshot || !s_ui.quick_volume_icon) {
        return;
    }
    uint8_t percent;
    const bool connected = SNAPSHOT_FLAG(snapshot, BLUETOOTH_CONNECTED);
    const bool has_phone_value = connected && companion_phone_volume_get(&percent);
    const bool enabled = has_phone_value || (connected && snapshot->ble_media_hid_connected &&
                                             !snapshot->ble_media_hid_suspended);
    if (enabled != s_ui.quick_phone_volume_enabled) {
        s_ui.quick_phone_volume_enabled = enabled;
        lv_obj_set_style_text_color(s_ui.quick_volume_icon, enabled ? COLOR_TEXT : COLOR_MUTED, LV_PART_MAIN);
        lv_obj_set_style_bg_opa(s_ui.quick_volume_track, enabled ? LV_OPA_40 : LV_OPA_20, LV_PART_MAIN);
        if (!enabled) {
            if (s_ui.quick_level_drag_tile == s_ui.quick_volume_tile) {
                s_ui.quick_level_drag_tile = NULL;
            }
            if (UI_FLAG(QUICK_LEVEL_OVERLAY_ACTIVE) && s_ui.quick_level_overlay_kind == QUICK_LEVEL_PHONE_VOLUME) {
                quick_level_overlay_hide();
            }
        } else if (!has_phone_value) {
            // 系统蓝牙 HID 只支持相对调节，50% 为初始参考位置。
            quick_phone_volume_show(ESP_BMS_LVGL_PHONE_VOLUME_HID_REFERENCE_PERCENT);
        }
    }
    if (!enabled) {
        quick_phone_volume_show(0);
    } else if (has_phone_value && s_ui.quick_level_drag_tile != s_ui.quick_volume_tile &&
               !(UI_FLAG(QUICK_LEVEL_POINTER_ACTIVE) && s_ui.quick_level_overlay_kind == QUICK_LEVEL_PHONE_VOLUME)) {
        quick_phone_volume_show(percent);
    }
}

void update_quick_item_colors(const esp_bms_dashboard_snapshot_t *snapshot)
{
    quick_phone_volume_sync(snapshot);
    for (uint32_t index = 0; index < QUICK_PANEL_BUTTON_COUNT; ++index) {
        const uint8_t mask = (uint8_t)(1U << index);
        const bool actual = quick_item_active_from_snapshot(&QUICK_PANEL_ITEMS[index], snapshot);
        const bool inflight = (s_ui.quick_connectivity_inflight_flags & mask) != 0U;
        const bool pending = (s_ui.quick_connectivity_pending_flags & mask) != 0U;
        if (inflight &&
            actual == ui_flag_get(s_ui.quick_connectivity_inflight_targets, index)) {
            s_ui.quick_connectivity_inflight_flags &= (uint8_t)~mask;
            s_ui.quick_connectivity_inflight_targets &= (uint8_t)~mask;
            if (actual == ui_flag_get(s_ui.quick_panel_item_active_flags, index)) {
                s_ui.quick_connectivity_pending_flags &= (uint8_t)~mask;
            }
        }

        if (pending || (s_ui.quick_connectivity_inflight_flags & mask) != 0U) {
            quick_panel_item_apply_active(index, ui_flag_get(s_ui.quick_panel_item_active_flags, index));
        } else {
            quick_panel_item_apply_active(index, actual);
        }
    }

    if (s_ui.quick_connectivity_inflight_flags == 0U &&
        s_ui.quick_connectivity_pending_flags != 0U && !s_ui.quick_connectivity_timer) {
        quick_connectivity_timer_start(1U);
    }
}

static bool quick_level_overlay_matches(quick_level_kind_t kind)
{
    return UI_FLAG(QUICK_LEVEL_OVERLAY_ACTIVE) &&
           s_ui.quick_level_overlay_kind == (uint8_t)kind;
}

static void quick_level_save_timer_cancel(void)
{
    if (s_ui.quick_level_save_timer) {
        lv_timer_delete(s_ui.quick_level_save_timer);
        s_ui.quick_level_save_timer = NULL;
    }
}

static void quick_level_commit_current(void)
{
    if (!UI_FLAG(QUICK_LEVEL_OVERLAY_ACTIVE)) {
        return;
    }

    const quick_level_kind_t kind = (quick_level_kind_t)s_ui.quick_level_overlay_kind;
    quick_level_queue_value(kind, quick_level_current_value(kind), true);
}

static void quick_level_save_timer_cb(lv_timer_t *timer)
{
    (void)timer;
    s_ui.quick_level_save_timer = NULL;
    quick_level_commit_current();
    quick_level_overlay_hide();
}

static void quick_level_save_timer_restart(void)
{
    quick_level_save_timer_cancel();
    s_ui.quick_level_save_timer = lv_timer_create(quick_level_save_timer_cb,
                                                  QUICK_LEVEL_SAVE_DELAY_MS,
                                                  NULL);
    if (s_ui.quick_level_save_timer) {
        lv_timer_set_repeat_count(s_ui.quick_level_save_timer, 1);
    }
}

static void quick_level_overlay_opa_anim_cb(void *var, int32_t value)
{
    lv_obj_set_style_opa((lv_obj_t *)var, (lv_opa_t)value, LV_PART_MAIN);
}

static void quick_level_overlay_hide_completed_cb(lv_anim_t *anim)
{
    (void)anim;
    if (s_ui.quick_level_overlay) {
        set_obj_hidden(s_ui.quick_level_overlay, true);
        lv_obj_set_style_opa(s_ui.quick_level_overlay, LV_OPA_COVER, LV_PART_MAIN);
    }
}

static void quick_level_overlay_fade(lv_opa_t from, lv_opa_t to, lv_anim_completed_cb_t completed_cb)
{
    if (!s_ui.quick_level_overlay) {
        return;
    }

    lv_anim_delete(s_ui.quick_level_overlay, quick_level_overlay_opa_anim_cb);
    lv_anim_t anim;
    lv_anim_init(&anim);
    lv_anim_set_var(&anim, s_ui.quick_level_overlay);
    lv_anim_set_values(&anim, from, to);
    lv_anim_set_duration(&anim, QUICK_LEVEL_OVERLAY_FADE_MS);
    lv_anim_set_path_cb(&anim, lv_anim_path_ease_out);
    lv_anim_set_exec_cb(&anim, quick_level_overlay_opa_anim_cb);
    lv_anim_set_completed_cb(&anim, completed_cb);
    lv_anim_start(&anim);
}

static bool quick_level_pointer_on_track(void)
{
    lv_point_t point = { 0 };
    lv_obj_t *track = s_ui.quick_level_overlay_track;
    if (!track || !get_active_pointer(&point)) {
        return false;
    }

    lv_area_t area = { 0 };
    lv_obj_get_coords(track, &area);
    const int32_t margin = 28;
    return point.x >= area.x1 - margin &&
           point.x <= area.x2 + margin &&
           point.y >= area.y1 - margin &&
           point.y <= area.y2 + margin;
}

static void quick_level_overlay_layout(void)
{
    if (!s_ui.quick_level_overlay) {
        return;
    }

    lv_obj_set_pos(s_ui.quick_level_overlay, 0, 0);
    lv_obj_set_size(s_ui.quick_level_overlay, s_ui.width, s_ui.height);
    UI_SET_FLAG(QUICK_LEVEL_OVERLAY_HORIZONTAL, s_ui.width > s_ui.height);

    const bool horizontal = UI_FLAG(QUICK_LEVEL_OVERLAY_HORIZONTAL);
    const int32_t track_w = horizontal ? clamp_i32((s_ui.width * 2) / 3, 120, s_ui.width - 48) : 22;
    const int32_t track_h = horizontal ? 22 : clamp_i32((s_ui.height * 2) / 3, 112, s_ui.height - 64);
    int32_t track_x = (s_ui.width - track_w) / 2;
    int32_t track_y = (s_ui.height - track_h) / 2;

    if (horizontal) {
        track_y = clamp_i32(track_y, 4, s_ui.height - track_h - 4);
    } else {
        track_x = clamp_i32(track_x, 4, s_ui.width - track_w - 4);
    }

    if (s_ui.quick_level_overlay_value) {
        const int32_t value_y = horizontal ? (track_y > 34 ? track_y - 34 : track_y + track_h + 8) : 8;
        lv_obj_set_pos(s_ui.quick_level_overlay_value, 0, value_y);
        lv_obj_set_size(s_ui.quick_level_overlay_value, s_ui.width, 26);
    }
    if (s_ui.quick_level_overlay_track) {
        lv_obj_set_pos(s_ui.quick_level_overlay_track, track_x, track_y);
        lv_obj_set_size(s_ui.quick_level_overlay_track, track_w, track_h);
    }
}

static void quick_level_overlay_show(quick_level_kind_t kind)
{
    s_ui.quick_level_overlay_kind = (uint8_t)kind;
    UI_SET_FLAG(QUICK_LEVEL_OVERLAY_ACTIVE, true);
    UI_SET_FLAG(QUICK_LEVEL_OVERLAY_DRAGGED, false);
    UI_SET_FLAG(QUICK_LEVEL_POINTER_ACTIVE, false);
    UI_SET_FLAG(RETURN_SWIPE_TRACKING, false);
    s_ui.return_swipe_drag_dy = 0;
    UI_SET_FLAG(RETURN_SWIPE_CANCELLED, false);
    UI_SET_FLAG(QUICK_PANEL_INTERACTIVE, false);
    if (s_ui.quick_level_overlay) {
        quick_level_overlay_layout();
        lv_obj_set_style_opa(s_ui.quick_level_overlay, LV_OPA_TRANSP, LV_PART_MAIN);
        set_obj_hidden(s_ui.quick_level_overlay, false);
        lv_obj_move_foreground(s_ui.quick_level_overlay);
        quick_level_overlay_fade(LV_OPA_TRANSP, LV_OPA_COVER, NULL);
    }
    quick_level_overlay_update(kind, quick_level_current_value(kind));
    quick_level_save_timer_restart();
}

void quick_level_overlay_hide(void)
{
    quick_level_save_timer_cancel();
    UI_SET_FLAG(QUICK_LEVEL_OVERLAY_ACTIVE, false);
    UI_SET_FLAG(QUICK_LEVEL_OVERLAY_DRAGGED, false);
    UI_SET_FLAG(QUICK_LEVEL_POINTER_ACTIVE, false);
    UI_SET_FLAG(QUICK_PANEL_INTERACTIVE, UI_FLAG(QUICK_PANEL_OPEN) && !UI_FLAG(QUICK_PANEL_SETTLING));
    if (s_ui.quick_level_overlay) {
        quick_level_overlay_fade(lv_obj_get_style_opa(s_ui.quick_level_overlay, LV_PART_MAIN),
                                 LV_OPA_TRANSP,
                                 quick_level_overlay_hide_completed_cb);
    }
}

static bool quick_level_value_at_pointer(quick_level_kind_t kind,
                                         lv_obj_t *track,
                                         bool horizontal,
                                         uint8_t *value)
{
    lv_point_t point = { 0 };
    if (!track || !get_active_pointer(&point)) {
        return false;
    }

    lv_area_t area = { 0 };
    lv_obj_get_coords(track, &area);
    const int32_t minimum = kind == QUICK_LEVEL_BRIGHTNESS ? QUICK_BRIGHTNESS_MIN : QUICK_VOLUME_MIN;
    const int32_t maximum = kind == QUICK_LEVEL_BRIGHTNESS ? QUICK_BRIGHTNESS_MAX : QUICK_VOLUME_MAX;
    const int32_t extent = horizontal ? area.x2 - area.x1 : area.y2 - area.y1;
    const int32_t offset = horizontal ? point.x - area.x1 : area.y2 - point.y;
    const int32_t percent = minimum + (offset * (maximum - minimum)) / (extent > 0 ? extent : 1);
    *value = quick_level_snap_drag_value(kind, percent);
    return true;
}

static void quick_level_apply_pointer_value(quick_level_kind_t kind, uint8_t value, bool committed)
{
    if (kind == QUICK_LEVEL_PHONE_VOLUME) {
        quick_phone_volume_show(value);
        if (committed) {
            quick_level_queue_value(kind, value, true);
        }
    } else if (kind == QUICK_LEVEL_VOLUME) {
        set_quick_volume_value(value, true, committed);
    } else {
        set_quick_brightness_value(value, true, committed);
    }
}

static void quick_level_set_from_pointer(quick_level_kind_t kind)
{
    uint8_t value;
    if (!quick_level_overlay_matches(kind) ||
        !quick_level_value_at_pointer(kind, s_ui.quick_level_overlay_track,
                                      UI_FLAG(QUICK_LEVEL_OVERLAY_HORIZONTAL), &value)) {
        return;
    }

    UI_SET_FLAG(QUICK_LEVEL_OVERLAY_DRAGGED, true);
    quick_level_apply_pointer_value(kind, value, false);
    quick_level_save_timer_restart();
}

static void quick_level_overlay_event_cb(lv_event_t *event)
{
    if (!UI_FLAG(QUICK_LEVEL_OVERLAY_ACTIVE)) {
        return;
    }

    const quick_level_kind_t kind = (quick_level_kind_t)s_ui.quick_level_overlay_kind;
    const lv_event_code_t code = lv_event_get_code(event);
    if (code == LV_EVENT_PRESSED) {
        const bool on_track = quick_level_pointer_on_track();
        UI_SET_FLAG(QUICK_LEVEL_POINTER_ACTIVE, on_track);
        if (on_track) {
            quick_level_set_from_pointer(kind);
        } else {
            quick_level_commit_current();
            quick_level_overlay_hide();
        }
    } else if (code == LV_EVENT_PRESSING && UI_FLAG(QUICK_LEVEL_POINTER_ACTIVE)) {
        quick_level_set_from_pointer(kind);
    } else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        if (code == LV_EVENT_RELEASED && UI_FLAG(QUICK_LEVEL_POINTER_ACTIVE)) {
            quick_level_set_from_pointer(kind);
        }
        UI_SET_FLAG(QUICK_LEVEL_POINTER_ACTIVE, false);
    }
}

void quick_level_event_cb(lv_event_t *event)
{
    const quick_level_kind_t kind = (quick_level_kind_t)(uintptr_t)lv_event_get_user_data(event);
    const lv_event_code_t code = lv_event_get_code(event);
    lv_obj_t *tile = lv_event_get_target(event);
    if (!UI_FLAG(QUICK_PANEL_INTERACTIVE)) {
        return;
    }

    if (UI_FLAG(QUICK_EDIT_MODE)) {
        lv_obj_t *group = s_ui.quick_level_group;
        if (code == LV_EVENT_PRESSED) {
            quick_tile_set_scale(group, QUICK_TILE_SCALE_PRESSED);
        } else if (code == LV_EVENT_PRESSING) {
            quick_drag_update();
        } else if (code == LV_EVENT_LONG_PRESSED) {
            quick_tile_set_scale(group, QUICK_TILE_SCALE_LONG);
            quick_drag_begin(group, QUICK_DRAG_TARGET_LEVELS, 0);
        } else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
            quick_tile_set_scale(group, QUICK_TILE_SCALE_NORMAL);
            (void)quick_drag_end();
        }
        return;
    }

    const bool brightness = kind == QUICK_LEVEL_BRIGHTNESS;
    if (!brightness && !s_ui.quick_phone_volume_enabled) {
        return;
    }
    lv_obj_t *track = brightness ? s_ui.quick_brightness_track : s_ui.quick_volume_track;
    const bool horizontal = quick_level_tile_is_horizontal();
    uint8_t value = quick_level_current_value(kind);
    if (code == LV_EVENT_PRESSED) {
        if (quick_level_value_at_pointer(kind, track, horizontal, &value)) {
            s_ui.quick_level_drag_tile = tile;
            quick_panel_set_brightness_preview(brightness);
            quick_level_apply_pointer_value(kind, value, false);
        }
    } else if (code == LV_EVENT_PRESSING && s_ui.quick_level_drag_tile == tile) {
        if (quick_level_value_at_pointer(kind, track, horizontal, &value) &&
            value != quick_level_current_value(kind)) {
            quick_level_apply_pointer_value(kind, value, false);
        }
    } else if ((code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) && s_ui.quick_level_drag_tile == tile) {
        s_ui.quick_level_drag_tile = NULL;
        quick_panel_set_brightness_preview(false);
        if (code == LV_EVENT_RELEASED) {
            (void)quick_level_value_at_pointer(kind, track, horizontal, &value);
        }
        quick_level_apply_pointer_value(kind, value, true);
    } else if (code == LV_EVENT_CLICKED) {
        lv_point_t point;
        if (!get_active_pointer(&point)) {
            // 原生按键确认无指针坐标，沿用原有大滑条弹层。
            show_dashboard_view();
            quick_level_overlay_show(kind);
        }
    }
}

static void quick_level_tile(lv_obj_t *parent, int32_t x, int32_t y, int32_t w, int32_t h,
                             quick_level_kind_t kind)
{
    lv_obj_t *box = lv_obj_create(parent);
    clear_style(box);
    lv_obj_set_pos(box, x, y);
    lv_obj_set_size(box, w, h);
    lv_obj_add_flag(box, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_PRESS_LOCK);
    lv_obj_add_event_cb(box, quick_level_event_cb, LV_EVENT_PRESSED, (void *)(uintptr_t)kind);
    lv_obj_add_event_cb(box, quick_level_event_cb, LV_EVENT_PRESSING, (void *)(uintptr_t)kind);
    lv_obj_add_event_cb(box, quick_level_event_cb, LV_EVENT_RELEASED, (void *)(uintptr_t)kind);
    lv_obj_add_event_cb(box, quick_level_event_cb, LV_EVENT_PRESS_LOST, (void *)(uintptr_t)kind);
    lv_obj_add_event_cb(box, quick_level_event_cb, LV_EVENT_LONG_PRESSED, (void *)(uintptr_t)kind);
    lv_obj_add_event_cb(box, quick_level_event_cb, LV_EVENT_CLICKED, (void *)(uintptr_t)kind);

    const bool horizontal = quick_level_tile_is_horizontal();
    const bool brightness = kind == QUICK_LEVEL_BRIGHTNESS;
    const lv_font_t *font = &lv_font_montserrat_14;
    const int32_t icon_extent = 18;
    const bool enabled = brightness || s_ui.quick_phone_volume_enabled;
    const char *symbol = brightness || s_ui.quick_phone_volume_percent ? quick_level_icon(kind) : LV_SYMBOL_MUTE;
    const int32_t icon_w = horizontal ? icon_extent : w;
    const int32_t icon_h = horizontal ? h : icon_extent;
    lv_obj_t *icon = quick_symbol_icon(box, icon_w, icon_h, symbol, font);
    if (!horizontal) {
        lv_obj_set_y(icon, lv_obj_get_style_y(icon, LV_PART_MAIN) + h - icon_extent);
    }

    const int32_t thickness = clamp_i32((horizontal ? h : w) - 6, 1, 24);
    lv_obj_t *track = panel(box,
                            horizontal ? icon_extent + 2 : (w - thickness) / 2,
                            horizontal ? (h - thickness) / 2 : 1,
                            horizontal ? LV_MAX(1, w - icon_extent - 4) : thickness,
                            horizontal ? thickness : LV_MAX(1, h - icon_extent - 4),
                            COLOR_MUTED);
    lv_obj_set_style_bg_opa(track, enabled ? LV_OPA_40 : LV_OPA_20, LV_PART_MAIN);
    lv_obj_set_style_pad_all(track, 0, LV_PART_MAIN);
    lv_obj_set_style_radius(track, LV_RADIUS_CIRCLE, LV_PART_MAIN);
    lv_obj_clear_flag(track, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t *fill = panel(track, 0, 0, 0, 0, COLOR_ACCENT);
    lv_obj_set_style_radius(fill, LV_RADIUS_CIRCLE, LV_PART_MAIN);
    lv_obj_set_style_pad_all(fill, 0, LV_PART_MAIN);
    lv_obj_clear_flag(fill, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_align(fill, LV_ALIGN_BOTTOM_LEFT, 0, 0);

    if (brightness) {
        s_ui.quick_brightness_tile = box;
        s_ui.quick_brightness_track = track;
        s_ui.quick_brightness_fill = fill;
        set_quick_brightness_value(85U, false, true);
    } else {
        s_ui.quick_volume_tile = box;
        s_ui.quick_volume_track = track;
        s_ui.quick_volume_fill = fill;
        s_ui.quick_volume_icon = icon;
        lv_obj_set_style_text_color(icon, enabled ? COLOR_TEXT : COLOR_MUTED, LV_PART_MAIN);
        quick_level_tile_update(QUICK_LEVEL_PHONE_VOLUME, s_ui.quick_phone_volume_percent);
    }
}

void quick_level_group_create(lv_obj_t *parent, const quick_tile_rect_t *rect)
{
    lv_obj_t *group = panel(parent, rect->x, rect->y, rect->w, rect->h, COLOR_PANEL_ALT);
    lv_obj_set_style_bg_opa(group, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_radius(group, quick_control_corner_radius(rect->w, rect->h), LV_PART_MAIN);
    lv_obj_set_style_pad_all(group, 0, LV_PART_MAIN);
    s_ui.quick_level_group = group;

    const int32_t margin = 6;
    const int32_t width = LV_MAX(1, rect->w - 2 * margin);
    const int32_t height = LV_MAX(1, rect->h - 2 * margin);
#if CONFIG_ESP_BMS_LVGL_BRIDGE_BACKLIGHT_DIMMING
    const bool horizontal = quick_level_tile_is_horizontal();
    const int32_t split_w = horizontal ? width : width / 2;
    const int32_t split_h = horizontal ? height / 2 : height;
    quick_level_tile(group, margin, margin, split_w, split_h, QUICK_LEVEL_BRIGHTNESS);
    quick_level_tile(group, margin + (horizontal ? 0 : split_w), margin + (horizontal ? split_h : 0),
                     horizontal ? width : width - split_w, horizontal ? height - split_h : height,
                     QUICK_LEVEL_PHONE_VOLUME);
#else
    quick_level_tile(group, margin, margin, width, height, QUICK_LEVEL_PHONE_VOLUME);
#endif
}

void quick_level_overlay_create(lv_obj_t *parent)
{
    s_ui.quick_level_overlay = lv_obj_create(parent);
    clear_style(s_ui.quick_level_overlay);
    lv_obj_set_pos(s_ui.quick_level_overlay, 0, 0);
    lv_obj_set_size(s_ui.quick_level_overlay, s_ui.width, s_ui.height);
    lv_obj_set_style_bg_opa(s_ui.quick_level_overlay, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_opa(s_ui.quick_level_overlay, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_add_flag(s_ui.quick_level_overlay, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s_ui.quick_level_overlay, quick_level_overlay_event_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(s_ui.quick_level_overlay, quick_level_overlay_event_cb, LV_EVENT_PRESSING, NULL);
    lv_obj_add_event_cb(s_ui.quick_level_overlay, quick_level_overlay_event_cb, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(s_ui.quick_level_overlay, quick_level_overlay_event_cb, LV_EVENT_PRESS_LOST, NULL);
    lv_obj_add_flag(s_ui.quick_level_overlay, LV_OBJ_FLAG_HIDDEN);

    s_ui.quick_level_overlay_value = label(s_ui.quick_level_overlay,
                                           0,
                                           0,
                                           s_ui.width,
                                           26,
                                           &lv_font_montserrat_24);
    lv_obj_set_style_text_align(s_ui.quick_level_overlay_value, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
    lv_obj_set_style_text_color(s_ui.quick_level_overlay_value, COLOR_WHITE, LV_PART_MAIN);
    lv_obj_add_flag(s_ui.quick_level_overlay_value, LV_OBJ_FLAG_HIDDEN);

    s_ui.quick_level_overlay_track = lv_obj_create(s_ui.quick_level_overlay);
    clear_style(s_ui.quick_level_overlay_track);
    lv_obj_set_style_radius(s_ui.quick_level_overlay_track, 0, LV_PART_MAIN);
    lv_obj_set_style_bg_color(s_ui.quick_level_overlay_track, COLOR_WHITE, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(s_ui.quick_level_overlay_track, LV_OPA_40, LV_PART_MAIN);
    lv_obj_set_style_clip_corner(s_ui.quick_level_overlay_track, false, LV_PART_MAIN);
    lv_obj_add_flag(s_ui.quick_level_overlay_track, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s_ui.quick_level_overlay_track, quick_level_overlay_event_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(s_ui.quick_level_overlay_track, quick_level_overlay_event_cb, LV_EVENT_PRESSING, NULL);
    lv_obj_add_event_cb(s_ui.quick_level_overlay_track, quick_level_overlay_event_cb, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(s_ui.quick_level_overlay_track, quick_level_overlay_event_cb, LV_EVENT_PRESS_LOST, NULL);

    s_ui.quick_level_overlay_fill = lv_obj_create(s_ui.quick_level_overlay_track);
    clear_style(s_ui.quick_level_overlay_fill);
    lv_obj_set_style_radius(s_ui.quick_level_overlay_fill, 0, LV_PART_MAIN);
    lv_obj_set_style_bg_color(s_ui.quick_level_overlay_fill, COLOR_WHITE, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(s_ui.quick_level_overlay_fill, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_add_flag(s_ui.quick_level_overlay_fill, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s_ui.quick_level_overlay_fill, quick_level_overlay_event_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(s_ui.quick_level_overlay_fill, quick_level_overlay_event_cb, LV_EVENT_PRESSING, NULL);
    lv_obj_add_event_cb(s_ui.quick_level_overlay_fill, quick_level_overlay_event_cb, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(s_ui.quick_level_overlay_fill, quick_level_overlay_event_cb, LV_EVENT_PRESS_LOST, NULL);

    s_ui.quick_level_overlay_knob = lv_obj_create(s_ui.quick_level_overlay);
    clear_style(s_ui.quick_level_overlay_knob);
    lv_obj_set_size(s_ui.quick_level_overlay_knob, 1, 1);
    lv_obj_set_style_bg_opa(s_ui.quick_level_overlay_knob, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_add_flag(s_ui.quick_level_overlay_knob, LV_OBJ_FLAG_HIDDEN);
    quick_level_overlay_layout();
}

static void quick_rotate_toast_event_cb(lv_event_t *event)
{
    if (lv_event_get_code(event) != LV_EVENT_CLICKED ||
        !UI_FLAG(QUICK_ROTATE_TOAST_ACTIVE)) {
        return;
    }

    lv_indev_wait_release(lv_indev_active());
    perform_ui_action(ESP_BMS_LVGL_ACTION_ROTATE_DISPLAY, false);
}

void quick_toast_create(lv_obj_t *parent)
{
    s_ui.quick_toast = lv_obj_create(parent);
    clear_style(s_ui.quick_toast);
    lv_obj_set_size(s_ui.quick_toast, 1, 1);
    lv_obj_set_style_bg_color(s_ui.quick_toast, COLOR_PANEL_ALT, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(s_ui.quick_toast, LV_OPA_COVER, LV_PART_MAIN);

    s_ui.quick_toast_text = label(s_ui.quick_toast, 0, 0, 1, 1, &settings_zh_16);
    s_ui.quick_toast_rotate_title = label(s_ui.quick_toast, 0, 0, 1, 1, &settings_zh_13);
    s_ui.quick_toast_rotate_icon = label(s_ui.quick_toast, 0, 0, 1, 1, &lv_font_montserrat_24);
    s_ui.quick_toast_rotate_countdown = label(s_ui.quick_toast, 0, 0, 1, 1, &lv_font_montserrat_14);
    quick_toast_apply_normal_style();
    lv_obj_add_event_cb(s_ui.quick_toast, quick_rotate_toast_event_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_add_flag(s_ui.quick_toast, LV_OBJ_FLAG_HIDDEN);
}

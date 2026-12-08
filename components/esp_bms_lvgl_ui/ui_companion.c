#include "esp_bms_lvgl_ui_internal.h"
#include "esp_bms_companion_codec.h"

#define COMPANION_TTL_MS 45000U
#define COMPANION_PHONE_VOLUME_TTL_MS 15000U
#define COMPANION_PHONE_VOLUME_ACTION_TIMEOUT_MS 10000U
#define COMPANION_ACTION_SET_PHONE_VOLUME 6U
#define COMPANION_ACTION_NAVIGATION_ZOOM 7U
#define COMPANION_ACTION_NAVIGATION_THEME_GOOGLE 20U
#define COMPANION_ACTION_NAVIGATION_THEME_DRAGON 21U
#define COMPANION_ACTION_NAVIGATION_THEME_GTA 22U
#define COMPANION_TRANSFER_TIMEOUT_MS 15000U
#define COMPANION_MAX_IMAGE_PIXELS 153600U

typedef struct {
    lv_image_dsc_t image;
    uint8_t *shown;
    uint8_t *pending;
    esp_bms_companion_decoder_t decoder;
    uint32_t frame;
    uint32_t seen;
    uint32_t last_chunk;
    uint16_t width, height;
    int32_t display_width, display_height;
    lv_obj_t *view;
    lv_obj_t *theme_selector;
    bool suppress_navigation_click;
} companion_slot_t;

typedef enum {
    MUSIC_START, MUSIC_ROW, MUSIC_COMMIT, MUSIC_PLAYBACK, MUSIC_PROGRESS,
} music_operation_t;

typedef enum {
    MUSIC_TITLE, MUSIC_ARTIST, MUSIC_ROW_COUNT,
} music_field_t;

enum {
    MUSIC_RETIRED_LYRIC_FIELD = 2,
    MUSIC_PLAYBACK_PLAYING = 2,
};

typedef struct {
    uint8_t *data;
    esp_bms_companion_decoder_t decoder;
    uint16_t width, height;
    bool complete;
} music_row_transfer_t;

typedef struct {
    lv_image_dsc_t image;
    lv_obj_t *view;
    music_row_transfer_t pending;
} music_row_t;

static struct {
    music_row_t rows[MUSIC_ROW_COUNT];
    lv_obj_t *view;
    lv_obj_t *progress_track;
    lv_obj_t *progress_bar;
    lv_obj_t *progress_elapsed;
    lv_obj_t *progress_duration;
    uint32_t track, shown_track;
    uint32_t seen, pending_seen;
    uint32_t position_ms, duration_ms, position_tick;
    int32_t width, height;
    uint8_t playback, pending_playback;
    bool staging;
} music_rows;

static companion_slot_t navigation;
static lv_timer_t *companion_timer;
static uint32_t last_contact;
static bool contact_seen;
static uint32_t action_sequence;
static struct { uint32_t id, action, time; } actions[8];
static unsigned action_count;
static uint32_t active_ble_session;
static struct {
    uint32_t session;
    uint32_t seen;
    uint32_t revision;
    uint8_t percent;
} phone_volume;
static struct {
    uint32_t id;
    uint32_t time;
    uint32_t report_revision_at_delivery;
    uint8_t percent;
    bool active;
    bool delivered;
} phone_volume_request;

void esp_bms_lvgl_ui_companion_ble_session(uint32_t session)
{
    __atomic_store_n(&active_ble_session, session, __ATOMIC_RELEASE);
}

static bool companion_ble_session_is_current(uint32_t session)
{
    return session != 0 && session == __atomic_load_n(&active_ble_session, __ATOMIC_ACQUIRE);
}

static bool companion_phone_volume_is_fresh(void)
{
    if (!companion_ble_session_is_current(phone_volume.session) ||
        lv_tick_get() - phone_volume.seen >= COMPANION_PHONE_VOLUME_TTL_MS) {
        phone_volume_request.active = false;
        return false;
    }
    if (phone_volume_request.active &&
        lv_tick_get() - phone_volume_request.time >= COMPANION_PHONE_VOLUME_ACTION_TIMEOUT_MS) {
        phone_volume_request.active = false;
    }
    return true;
}

bool companion_phone_volume_get(uint8_t *percent)
{
    if (!companion_phone_volume_is_fresh()) return false;
    if (percent) *percent = phone_volume_request.active ? phone_volume_request.percent : phone_volume.percent;
    return true;
}

bool companion_phone_volume_set(uint8_t percent)
{
    uint8_t current;
    if (percent > 100U || !companion_phone_volume_get(&current)) return false;
    if (percent == current) return true;
    if (++action_sequence == 0) ++action_sequence;
    phone_volume_request.id = action_sequence;
    phone_volume_request.time = lv_tick_get();
    phone_volume_request.percent = percent;
    phone_volume_request.active = true;
    phone_volume_request.delivered = false;
    return true;
}

esp_err_t esp_bms_lvgl_ui_companion_phone_volume_report(uint32_t session, uint8_t percent)
{
    if (percent > 100U) return ESP_ERR_INVALID_ARG;
    if (!companion_ble_session_is_current(session)) return ESP_ERR_INVALID_STATE;
    const bool was_fresh = companion_phone_volume_is_fresh();
    phone_volume.session = session;
    phone_volume.seen = lv_tick_get();
    ++phone_volume.revision;
    phone_volume.percent = percent;
    if (was_fresh && phone_volume_request.active && !phone_volume_request.id) {
        phone_volume_request.active = false;
    }
    return ESP_OK;
}

void esp_bms_lvgl_ui_companion_ble_action(uint32_t session, uint32_t *id, uint32_t *action, uint8_t *value)
{
    esp_bms_lvgl_ui_companion_action(id, action);
    *value = 0;
    if (*id || !companion_ble_session_is_current(session) || !companion_phone_volume_is_fresh() ||
        !phone_volume_request.active || !phone_volume_request.id) return;
    *id = phone_volume_request.id;
    *action = COMPANION_ACTION_SET_PHONE_VOLUME;
    *value = phone_volume_request.percent;
    if (!phone_volume_request.delivered) {
        phone_volume_request.delivered = true;
        phone_volume_request.report_revision_at_delivery = phone_volume.revision;
    }
}

bool esp_bms_lvgl_ui_companion_phone_volume_ack(uint32_t session, uint32_t id)
{
    if (!id || !companion_ble_session_is_current(session) || !companion_phone_volume_is_fresh() ||
        !phone_volume_request.active || !phone_volume_request.delivered || phone_volume_request.id != id) return false;
    /* ACK 停止重发，手机实际值可以在其前后到达。 */
    phone_volume_request.id = 0;
    if (phone_volume.revision != phone_volume_request.report_revision_at_delivery) {
        phone_volume_request.active = false;
    }
    return true;
}

bool esp_bms_lvgl_ui_companion_connected(void)
{
    return contact_seen && lv_tick_get() - last_contact < COMPANION_TTL_MS;
}

bool companion_music_playing(bool *playing)
{
    if (!music_rows.shown_track || !music_rows.playback || lv_tick_get() - music_rows.seen >= COMPANION_TTL_MS ||
        music_rows.width != s_ui.width || music_rows.height != s_ui.height - 120) return false;
    *playing = music_rows.playback == 2;
    return true;
}

void esp_bms_lvgl_ui_companion_action(uint32_t *id, uint32_t *action)
{
    while (action_count && lv_tick_get() - actions[0].time > 10000U) {
        --action_count;
        memmove(actions, actions + 1, action_count * sizeof(actions[0]));
    }
    *id = action_count ? actions[0].id : 0;
    *action = action_count ? actions[0].action : 0;
}

static bool companion_queue_action(uint32_t action)
{
    if (!esp_bms_lvgl_ui_companion_connected() || action_count == 8) return false;
    if (++action_sequence == 0) ++action_sequence;
    actions[action_count].id = action_sequence;
    actions[action_count].action = action;
    actions[action_count].time = lv_tick_get();
    ++action_count;
    return true;
}

static void companion_theme_selector_deleted(lv_event_t *event)
{
    companion_slot_t *slot = lv_event_get_user_data(event);
    slot->theme_selector = NULL;
}

static void companion_theme_selected(lv_event_t *event)
{
    const uint32_t action = (uint32_t)(uintptr_t)lv_event_get_user_data(event);
    if (companion_queue_action(action) && navigation.theme_selector) {
        navigation.suppress_navigation_click = true;
        lv_obj_delete(navigation.theme_selector);
    }
}

static void companion_navigation_touch(lv_event_t *event)
{
    const lv_event_code_t code = lv_event_get_code(event);
    if (code == LV_EVENT_CLICKED) {
        if (navigation.suppress_navigation_click) {
            navigation.suppress_navigation_click = false;
        } else if (!navigation.theme_selector) {
            companion_queue_action(COMPANION_ACTION_NAVIGATION_ZOOM);
        }
        return;
    }
    if (code != LV_EVENT_LONG_PRESSED || navigation.theme_selector || !navigation.view) return;

    const int32_t width = s_ui.width * 86 / 100;
    const int32_t height = s_ui.height * 24 / 100;
    lv_obj_t *selector = panel(navigation.view, (s_ui.width - width) / 2,
                               (s_ui.height - height) / 2, width, height, COLOR_PANEL_ALT);
    if (!selector) return;
    navigation.theme_selector = selector;
    lv_obj_add_flag(selector, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(selector, companion_theme_selector_deleted, LV_EVENT_DELETE, &navigation);
    const char *names[] = {"Google", "Dragon", "GTA"};
    const uint32_t actions_to_send[] = {
        COMPANION_ACTION_NAVIGATION_THEME_GOOGLE,
        COMPANION_ACTION_NAVIGATION_THEME_DRAGON,
        COMPANION_ACTION_NAVIGATION_THEME_GTA,
    };
    const int32_t gap = 6;
    const int32_t button_width = (width - 24 - gap * 2) / 3;
    for (size_t i = 0; i < 3; ++i) {
        lv_obj_t *button = panel(selector, 6 + (button_width + gap) * (int32_t)i,
                                 height / 3, button_width, height / 3, COLOR_BG);
        if (!button) {
            lv_obj_delete(selector);
            return;
        }
        lv_obj_add_flag(button, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(button, companion_theme_selected, LV_EVENT_CLICKED,
                            (void *)(uintptr_t)actions_to_send[i]);
        lv_obj_t *text = label(button, 0, 0, button_width, height / 3, &lv_font_montserrat_14);
        if (!text) {
            lv_obj_delete(selector);
            return;
        }
        lv_label_set_text_static(text, names[i]);
        lv_obj_set_style_text_align(text, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
        lv_obj_set_style_text_color(text, COLOR_BOOT_CYAN, LV_PART_MAIN);
    }
}

void companion_music_control_event(lv_event_t *event)
{
    if (s_ui.last_snapshot.ble_media_hid_connected && !s_ui.last_snapshot.ble_media_hid_suspended) {
        action_event_cb(event);
        return;
    }
    if (lv_event_get_code(event) != LV_EVENT_CLICKED || process_return_swipe_event(LV_EVENT_CLICKED, false) ||
        !esp_bms_lvgl_ui_companion_connected() || action_count == 8) return;
    const esp_bms_lvgl_action_t value = (esp_bms_lvgl_action_t)(uintptr_t)lv_event_get_user_data(event);
    uint32_t action = 0;
    switch (value) {
        case ESP_BMS_LVGL_ACTION_PHONE_MEDIA_PREVIOUS: action = 1; break;
        case ESP_BMS_LVGL_ACTION_MEDIA_PLAY_PAUSE: action = 2; break;
        case ESP_BMS_LVGL_ACTION_PHONE_MEDIA_NEXT: action = 3; break;
        case ESP_BMS_LVGL_ACTION_PHONE_MEDIA_VOLUME_DOWN: action = 4; break;
        case ESP_BMS_LVGL_ACTION_PHONE_MEDIA_VOLUME_UP: action = 5; break;
        default: return;
    }
    if (++action_sequence == 0) ++action_sequence;
    actions[action_count].id = action_sequence;
    actions[action_count].action = action;
    actions[action_count].time = lv_tick_get();
    ++action_count;
}
/* Shared with CompanionFrame.kt; opaque BGRA palette for LVGL I4. */
static const uint32_t palette[16] = {
    0xff080a0e, 0xff162029, 0xff303c49, 0xff556578,
    0xff8091a5, 0xffa9b4c8, 0xffd5e0ee, 0xffffffff,
    0xff00e5ff, 0xff0066ff, 0xff74d6b5, 0xff20e87b,
    0xffffc857, 0xffff6b6b, 0xff4a90d9, 0xff5bbf5b,
};

static void companion_view_deleted(lv_event_t *event)
{
    companion_slot_t *slot = lv_event_get_user_data(event);
    slot->view = NULL;
}

static void companion_drop_shown(companion_slot_t *slot)
{
    if (slot->view) lv_obj_delete(slot->view);
    lv_image_cache_drop(&slot->image);
    free(slot->shown);
    slot->shown = NULL;
}

static void companion_clear(companion_slot_t *slot)
{
    companion_drop_shown(slot);
    free(slot->pending);
    memset(slot, 0, sizeof(*slot));
}

static void music_title_set_x(void *image, int32_t x)
{
    lv_obj_set_x(image, x);
}

static void music_title_animate(lv_obj_t *image, int32_t distance)
{
    const uint32_t duration = LV_MAX(350U, (uint32_t)distance * 1000U / 30U);
    lv_anim_t animation;
    lv_anim_init(&animation);
    lv_anim_set_var(&animation, image);
    lv_anim_set_exec_cb(&animation, music_title_set_x);
    lv_anim_set_values(&animation, 0, -distance);
    lv_anim_set_duration(&animation, duration);
    lv_anim_set_delay(&animation, 1000);
    lv_anim_set_reverse_duration(&animation, duration);
    lv_anim_set_reverse_delay(&animation, 1000);
    lv_anim_set_repeat_count(&animation, LV_ANIM_REPEAT_INFINITE);
    lv_anim_set_repeat_delay(&animation, 1000);
    lv_anim_start(&animation);
}

static void music_rows_drop_pending(music_row_transfer_t *pending)
{
    free(pending->data);
    memset(pending, 0, sizeof(*pending));
}

static void music_rows_drop_image(music_row_t *row)
{
    if (row->view) lv_obj_delete(row->view);
    if (!row->image.data) return;
    lv_image_cache_drop(&row->image);
    free((void *)row->image.data);
    memset(&row->image, 0, sizeof(row->image));
}

static void music_rows_clear(void)
{
    if (music_rows.view) lv_obj_delete(music_rows.view);
    for (size_t i = 0; i < MUSIC_ROW_COUNT; ++i) {
        music_rows_drop_image(&music_rows.rows[i]);
        music_rows_drop_pending(&music_rows.rows[i].pending);
    }
    memset(&music_rows, 0, sizeof(music_rows));
}

static void music_rows_expire(uint32_t now)
{
    if (!music_rows.track) return;
    if (music_rows.width != s_ui.width || music_rows.height != s_ui.height - 120) {
        music_rows_clear();
        return;
    }
    if (music_rows.shown_track && now - music_rows.seen >= COMPANION_TTL_MS) {
        if (music_rows.view) lv_obj_delete(music_rows.view);
        for (size_t i = 0; i < MUSIC_ROW_COUNT; ++i) music_rows_drop_image(&music_rows.rows[i]);
        music_rows.shown_track = 0;
    }
    if (music_rows.staging && now - music_rows.pending_seen >= COMPANION_TRANSFER_TIMEOUT_MS) {
        for (size_t i = 0; i < MUSIC_ROW_COUNT; ++i) music_rows_drop_pending(&music_rows.rows[i].pending);
        music_rows.staging = false;
    }
    if (!music_rows.staging && !music_rows.shown_track) music_rows_clear();
}

static void music_rows_band(uint8_t field, int32_t *top, int32_t *height)
{
    static const uint8_t y_start[] = { 17, 36 };
    static const uint8_t y_end[] = { 36, 55 };
    *top = music_rows.height * y_start[field] / 100;
    *height = (music_rows.height * y_end[field] + 99) / 100 - *top;
}

static void music_rows_view_deleted(lv_event_t *event)
{
    lv_obj_t **view = lv_event_get_user_data(event);
    *view = NULL;
}

static uint32_t music_rows_position_at(uint32_t now)
{
    if (music_rows.duration_ms == 0U) return 0U;
    if (music_rows.playback != MUSIC_PLAYBACK_PLAYING) {
        return LV_MIN(music_rows.position_ms, music_rows.duration_ms);
    }
    const uint64_t position = (uint64_t)music_rows.position_ms + (uint32_t)(now - music_rows.position_tick);
    return (uint32_t)LV_MIN(position, music_rows.duration_ms);
}

bool companion_music_progress(uint32_t *position_ms, uint32_t *duration_ms)
{
    if (!music_rows.shown_track || music_rows.duration_ms == 0U) return false;
    if (position_ms) *position_ms = music_rows_position_at(lv_tick_get());
    if (duration_ms) *duration_ms = music_rows.duration_ms;
    return true;
}

static void music_rows_progress_refresh(uint32_t now)
{
    if (!music_rows.progress_track || !music_rows.progress_bar ||
        !music_rows.progress_elapsed || !music_rows.progress_duration) return;
    if (!music_rows.shown_track || music_rows.duration_ms == 0U) {
        lv_obj_add_flag(music_rows.progress_track, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(music_rows.progress_bar, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(music_rows.progress_elapsed, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(music_rows.progress_duration, LV_OBJ_FLAG_HIDDEN);
        return;
    }

    const uint32_t position = music_rows_position_at(now);
    lv_obj_remove_flag(music_rows.progress_track, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(music_rows.progress_bar, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(music_rows.progress_elapsed, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(music_rows.progress_duration, LV_OBJ_FLAG_HIDDEN);
    const int32_t width = lv_obj_get_width(music_rows.progress_track);
    const int32_t filled = (int32_t)((uint64_t)width * position / music_rows.duration_ms);
    lv_obj_set_width(music_rows.progress_bar, LV_MAX(1, filled));
    char elapsed[12], duration[12];
    const uint32_t elapsed_seconds = position / 1000U;
    const uint32_t duration_seconds = music_rows.duration_ms / 1000U;
    (void)snprintf(elapsed, sizeof(elapsed), "%lu:%02lu",
                   (unsigned long)(elapsed_seconds / 60U), (unsigned long)(elapsed_seconds % 60U));
    (void)snprintf(duration, sizeof(duration), "%lu:%02lu",
                   (unsigned long)(duration_seconds / 60U), (unsigned long)(duration_seconds % 60U));
    lv_label_set_text(music_rows.progress_elapsed, elapsed);
    lv_label_set_text(music_rows.progress_duration, duration);
}

static void music_rows_setup_view(lv_obj_t *view)
{
    clear_style(view);
    lv_obj_remove_flag(view, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_OVERFLOW_VISIBLE);
    lv_obj_add_flag(view, LV_OBJ_FLAG_EVENT_BUBBLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
}

static bool music_rows_render(uint8_t field)
{
    music_row_t *row = &music_rows.rows[field];
    if (!row->image.data || row->view) return true;
    const int32_t viewport = music_rows.width * 7 / 8;
    int32_t top, band;
    music_rows_band(field, &top, &band);
    lv_obj_t *clip = lv_obj_create(music_rows.view);
    if (!clip) return false;
    music_rows_setup_view(clip);
    lv_obj_set_size(clip, viewport, band);
    lv_obj_set_pos(clip, (music_rows.width - viewport) / 2, top);
    lv_obj_t *image = lv_image_create(clip);
    if (!image) {
        lv_obj_delete(clip);
        return false;
    }
    lv_obj_remove_flag(image, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_image_set_inner_align(image, LV_IMAGE_ALIGN_TOP_LEFT);
    lv_image_set_src(image, &row->image);
    lv_obj_set_size(image, row->image.header.w, row->image.header.h);
    const int32_t distance = (int32_t)row->image.header.w - viewport;
    lv_obj_set_pos(image, distance > 0 ? 0 : -distance / 2, (band - (int32_t)row->image.header.h) / 2);
    row->view = clip;
    lv_obj_add_event_cb(clip, music_rows_view_deleted, LV_EVENT_DELETE, &row->view);
    if (distance > 0) music_title_animate(image, distance);
    return true;
}

static void music_rows_refresh(void)
{
    if (!music_rows.shown_track || !s_ui.music_page ||
        !dashboard_page_content_ready(ESP_BMS_LVGL_PAGE_MUSIC)) return;
    if (!music_rows.view) {
        lv_obj_t *view = lv_obj_create(s_ui.music_page);
        if (!view) return;
        music_rows.view = view;
        music_rows_setup_view(view);
        lv_obj_set_size(view, music_rows.width, music_rows.height);
        lv_obj_set_pos(view, 0, 0);
        lv_obj_set_style_bg_color(view, lv_color_hex(palette[0] & 0xffffffU), 0);
        lv_obj_set_style_bg_opa(view, LV_OPA_COVER, 0);
        lv_obj_add_event_cb(view, music_rows_view_deleted, LV_EVENT_DELETE, &music_rows.view);

        lv_obj_t *heading = label(view, 0, music_rows.height * 2 / 100,
                                  music_rows.width, music_rows.height * 15 / 100, &lv_font_montserrat_14);
        lv_label_set_text_static(heading, "MUSIC");
        lv_obj_set_style_text_align(heading, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_style_text_color(heading, COLOR_BOOT_CYAN, 0);
        lv_obj_t *divider = panel(view, music_rows.width * 9 / 100, music_rows.height * 58 / 100,
                                  music_rows.width * 82 / 100, 2, lv_color_hex(palette[2] & 0xffffffU));
        lv_obj_remove_flag(divider, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);

        const int32_t progress_x = music_rows.width * 10 / 100;
        const int32_t progress_y = music_rows.height * 72 / 100;
        const int32_t progress_width = music_rows.width * 80 / 100;
        music_rows.progress_track = panel(view, progress_x, progress_y, progress_width, 6,
                                          lv_color_hex(palette[2] & 0xffffffU));
        music_rows.progress_bar = panel(view, progress_x, progress_y, 1, 6, COLOR_BOOT_CYAN);
        music_rows.progress_elapsed = label(view, music_rows.width * 10 / 100,
                                              music_rows.height * 78 / 100,
                                              music_rows.width / 3, 20, &lv_font_montserrat_14);
        music_rows.progress_duration = label(view, music_rows.width * 57 / 100,
                                               music_rows.height * 78 / 100,
                                               music_rows.width / 3, 20, &lv_font_montserrat_14);
        if (music_rows.progress_track && music_rows.progress_bar &&
            music_rows.progress_elapsed && music_rows.progress_duration) {
            lv_obj_remove_flag(music_rows.progress_track, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
            lv_obj_remove_flag(music_rows.progress_bar, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
            lv_obj_set_style_pad_all(music_rows.progress_track, 0, LV_PART_MAIN);
            lv_obj_set_style_pad_all(music_rows.progress_bar, 0, LV_PART_MAIN);
            lv_obj_set_style_radius(music_rows.progress_track, LV_RADIUS_CIRCLE, LV_PART_MAIN);
            lv_obj_set_style_radius(music_rows.progress_bar, LV_RADIUS_CIRCLE, LV_PART_MAIN);
            lv_obj_set_style_text_color(music_rows.progress_elapsed,
                                        lv_color_hex(palette[5] & 0xffffffU), LV_PART_MAIN);
            lv_obj_set_style_text_color(music_rows.progress_duration,
                                        lv_color_hex(palette[5] & 0xffffffU), LV_PART_MAIN);
            lv_obj_set_style_text_align(music_rows.progress_duration, LV_TEXT_ALIGN_RIGHT, LV_PART_MAIN);
            lv_obj_add_event_cb(music_rows.progress_track, music_rows_view_deleted, LV_EVENT_DELETE,
                                &music_rows.progress_track);
            lv_obj_add_event_cb(music_rows.progress_bar, music_rows_view_deleted, LV_EVENT_DELETE,
                                &music_rows.progress_bar);
            lv_obj_add_event_cb(music_rows.progress_elapsed, music_rows_view_deleted, LV_EVENT_DELETE,
                                &music_rows.progress_elapsed);
            lv_obj_add_event_cb(music_rows.progress_duration, music_rows_view_deleted, LV_EVENT_DELETE,
                                &music_rows.progress_duration);
        }
    }
    if (!music_rows_render(MUSIC_TITLE) || !music_rows_render(MUSIC_ARTIST)) {
        /* 标题和歌手必须在同一次刷新中显示。 */
        lv_obj_delete(music_rows.view);
        return;
    }
    music_rows_progress_refresh(lv_tick_get());
}

static void music_rows_publish(music_row_t *row)
{
    music_row_transfer_t *pending = &row->pending;
    music_rows_drop_image(row);
    if (pending->data) {
        row->image = (lv_image_dsc_t){
            .header = { .magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_I4,
                        .w = pending->width, .h = pending->height, .stride = pending->width / 2U },
            .data_size = sizeof(palette) + pending->decoder.capacity,
            .data = pending->data,
        };
    }
    memset(pending, 0, sizeof(*pending));
}

static bool music_rows_decode(music_row_transfer_t *pending, uint32_t offset,
                              const uint8_t *data, size_t length)
{
    esp_bms_companion_decoder_t *decoder = &pending->decoder;
    if (!pending->data || pending->complete || offset > decoder->count || length > decoder->count - offset ||
        !esp_bms_companion_decode(decoder, offset, data, length)) return false;
    if (decoder->written == decoder->count) {
        if (decoder->run_state != 0) return false;
        pending->complete = true;
    }
    return true;
}

static esp_err_t music_rows_receive(uint8_t field, uint16_t width, uint16_t height,
                                    uint32_t offset, const uint8_t *data, size_t length)
{
    if (!data && length) return ESP_ERR_INVALID_ARG;
    if (!music_rows.staging) return ESP_ERR_INVALID_STATE;
    music_row_t *row = &music_rows.rows[field];
    music_row_transfer_t *pending = &row->pending;
    if (!offset) {
        if (!width && !height && !length) {
            music_rows_drop_pending(pending);
            pending->complete = true;
        } else {
            int32_t top, band;
            music_rows_band(field, &top, &band);
            const int32_t max_width = field == MUSIC_TITLE ? (int32_t)ESP_BMS_COMPANION_MUSIC_TITLE_MAX_WIDTH
                                                          : music_rows.width * 7 / 8;
            const size_t pixels = (size_t)width * height;
            if (!length || width < 2 || (width & 1U) || width > max_width || !height || height > band ||
                pixels > COMPANION_MAX_IMAGE_PIXELS || length > pixels) return ESP_ERR_INVALID_ARG;
            const size_t size = pixels / 2U;
            /* 新行首块校验成功后才替换未完成的分片。 */
            music_row_transfer_t next = { .width = width, .height = height, .data = malloc(sizeof(palette) + size) };
            if (!next.data) return ESP_ERR_NO_MEM;
            memcpy(next.data, palette, sizeof(palette));
            next.decoder = (esp_bms_companion_decoder_t){
                .pixels = next.data + sizeof(palette), .capacity = size, .count = size * 2U,
            };
            if (!music_rows_decode(&next, 0, data, length)) {
                free(next.data);
                return ESP_ERR_INVALID_ARG;
            }
            music_rows_drop_pending(pending);
            *pending = next;
        }
    } else {
        if (!length || ((width || height) && (width != pending->width || height != pending->height))) {
            return ESP_ERR_INVALID_ARG;
        }
        if (!music_rows_decode(pending, offset, data, length)) {
            if (!pending->complete && pending->decoder.written == pending->decoder.count) {
                music_rows_drop_pending(pending);
            }
            return ESP_ERR_INVALID_ARG;
        }
    }
    return ESP_OK;
}

static void companion_refresh(lv_timer_t *timer)
{
    (void)timer;
    const uint32_t now = lv_tick_get();
    music_rows_expire(now);
    set_music_page(&s_ui.last_snapshot);
    music_rows_refresh();

    companion_slot_t *nav = &navigation;
    if (nav->pending && now - nav->last_chunk > COMPANION_TRANSFER_TIMEOUT_MS) {
        free(nav->pending);
        nav->pending = NULL;
    }
    if (nav->shown && now - nav->seen > COMPANION_TTL_MS) companion_drop_shown(nav);
    if (!nav->shown || !s_ui.navigation_page || !dashboard_page_content_ready(ESP_BMS_LVGL_PAGE_NAVIGATION)) return;
    if (nav->image.header.w != (uint32_t)s_ui.width || nav->image.header.h != (uint32_t)s_ui.height) {
        if (nav->view) lv_obj_add_flag(nav->view, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    if (!nav->view) {
        nav->view = lv_image_create(s_ui.navigation_page);
        if (!nav->view) return;
        lv_obj_add_flag(nav->view, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_EVENT_BUBBLE |
                                  LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_remove_flag(nav->view, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_event_cb(nav->view, companion_view_deleted, LV_EVENT_DELETE, nav);
        lv_obj_add_event_cb(nav->view, companion_navigation_touch, LV_EVENT_CLICKED, nav);
        lv_obj_add_event_cb(nav->view, companion_navigation_touch, LV_EVENT_LONG_PRESSED, nav);
        lv_image_set_src(nav->view, &nav->image);
        lv_image_set_inner_align(nav->view, LV_IMAGE_ALIGN_TOP_LEFT);
        lv_obj_set_size(nav->view, s_ui.width, s_ui.height);
        lv_obj_set_pos(nav->view, 0, 0);
    }
    lv_obj_remove_flag(nav->view, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(nav->view);
}

esp_err_t esp_bms_lvgl_ui_companion_music(uint8_t operation, uint8_t field, uint32_t track,
                                        uint16_t width, uint16_t height, uint32_t offset,
                                        const uint8_t *data, size_t length)
{
    if (!track || operation > MUSIC_PROGRESS ||
        (operation != MUSIC_ROW && (width || height || offset)) ||
        (operation != MUSIC_ROW && operation != MUSIC_PROGRESS && length) ||
        (operation == MUSIC_PROGRESS && (!data || length != 8U)) ||
        (operation == MUSIC_COMMIT && field != 0)) return ESP_ERR_INVALID_ARG;
    if (operation == MUSIC_ROW) {
        /* 旧歌词包直接忽略，避免影响旧版 App 的同步会话。 */
        if (field == MUSIC_RETIRED_LYRIC_FIELD) return ESP_OK;
        if (field >= MUSIC_ROW_COUNT) return ESP_ERR_INVALID_ARG;
    } else if (field > MUSIC_PLAYBACK_PLAYING) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!companion_timer) companion_timer = lv_timer_create(companion_refresh, 250, NULL);
    if (!companion_timer) return ESP_ERR_NO_MEM;
    const uint32_t now = lv_tick_get();
    music_rows_expire(now);
    if (operation != MUSIC_START && track != music_rows.track) return ESP_ERR_INVALID_STATE;

    switch (operation) {
    case MUSIC_START:
        if (s_ui.width < 2 || s_ui.height <= 120) return ESP_ERR_INVALID_STATE;
        /* Stage the next title and artist together under the LVGL lock. */
        companion_clear(&navigation);
        for (size_t i = 0; i < MUSIC_ROW_COUNT; ++i) music_rows_drop_pending(&music_rows.rows[i].pending);
        music_rows.track = track;
        music_rows.staging = true;
        music_rows.width = s_ui.width;
        music_rows.height = s_ui.height - 120;
        music_rows.pending_playback = field;
        music_rows.position_ms = 0U;
        music_rows.duration_ms = 0U;
        music_rows.position_tick = now;
        break;
    case MUSIC_ROW: {
        if (!music_rows.staging && music_rows.shown_track != track) return ESP_ERR_INVALID_STATE;
        const esp_err_t result = music_rows_receive(field, width, height, offset, data, length);
        if (result != ESP_OK) return result;
        break;
    }
    case MUSIC_COMMIT:
        if (!music_rows.staging) {
            if (music_rows.shown_track != track) return ESP_ERR_INVALID_STATE;
            break;
        }
        if (!music_rows.rows[MUSIC_TITLE].pending.complete || !music_rows.rows[MUSIC_ARTIST].pending.complete) {
            return ESP_ERR_INVALID_STATE;
        }
        /* LVGL 逐行解码 I4 时，源图和绘制区域必须等大。 */
        for (size_t i = 0; i < MUSIC_ROW_COUNT; ++i) music_rows_publish(&music_rows.rows[i]);
        music_rows.shown_track = track;
        music_rows.playback = music_rows.pending_playback;
        music_rows.staging = false;
        break;
    case MUSIC_PLAYBACK:
        if (music_rows.staging) music_rows.pending_playback = field;
        else if (music_rows.shown_track == track) {
            music_rows.position_ms = music_rows_position_at(now);
            music_rows.position_tick = now;
            music_rows.playback = field;
        }
        else return ESP_ERR_INVALID_STATE;
        break;
    case MUSIC_PROGRESS: {
        if (music_rows.shown_track != track) return ESP_ERR_INVALID_STATE;
        const uint32_t position = (uint32_t)data[0] | ((uint32_t)data[1] << 8) |
                                  ((uint32_t)data[2] << 16) | ((uint32_t)data[3] << 24);
        const uint32_t duration = (uint32_t)data[4] | ((uint32_t)data[5] << 8) |
                                  ((uint32_t)data[6] << 16) | ((uint32_t)data[7] << 24);
        music_rows.position_ms = duration ? LV_MIN(position, duration) : 0U;
        music_rows.duration_ms = duration;
        music_rows.playback = field;
        music_rows.position_tick = now;
        break;
    }
    }
    if (music_rows.staging) music_rows.pending_seen = now;
    if (music_rows.shown_track) music_rows.seen = now;
    last_contact = now;
    contact_seen = true;
    if (operation != MUSIC_ROW) {
        companion_refresh(NULL);
    }
    return ESP_OK;
}

int esp_bms_lvgl_ui_companion_page(void)
{
    return s_ui.page == ESP_BMS_LVGL_PAGE_MUSIC ? 0 : s_ui.page == ESP_BMS_LVGL_PAGE_NAVIGATION ? 1 : -1;
}

static esp_err_t companion_commit(companion_slot_t *s, uint32_t frame)
{
    if (!s->pending || frame != s->frame) return ESP_ERR_INVALID_STATE;
    if (s->decoder.written != s->decoder.count || s->decoder.run_state) return ESP_ERR_INVALID_ARG;
    const int32_t width = s_ui.width;
    const int32_t height = s_ui.height;
    if (width != s->display_width || height != s->display_height ||
        width < 2 || (width & 1) || width > 480 || height < 1 || height > 480 ||
        (size_t)width * height > COMPANION_MAX_IMAGE_PIXELS) return ESP_ERR_INVALID_STATE;

    const size_t image_size = sizeof(palette) + (size_t)width * height / 2U;
    uint8_t *image_data = s->pending;
    if (s->width != width || s->height != height) {
        /* LVGL 逐行解码 I4 时，源图和绘制区域必须等大。 */
        image_data = malloc(image_size);
        if (!image_data) return ESP_ERR_NO_MEM;
        memcpy(image_data, palette, sizeof(palette));
        esp_bms_companion_scale_i4(s->pending + sizeof(palette), s->width, s->height,
                                   image_data + sizeof(palette), width, height);
        free(s->pending);
    }

    companion_drop_shown(s);
    s->shown = image_data;
    s->pending = NULL;
    s->seen = lv_tick_get();
    s->image = (lv_image_dsc_t){
        .header = { .magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_I4,
                    .w = width, .h = height, .stride = width / 2U },
        .data_size = image_size,
        .data = s->shown,
    };
    last_contact = s->seen;
    contact_seen = true;
    companion_refresh(NULL);
    return ESP_OK;
}

esp_err_t esp_bms_lvgl_ui_companion(unsigned slot, const char *operation,
                                    uint32_t frame, uint16_t width, uint16_t height,
                                    size_t offset, const uint8_t *data, size_t length)
{
    if (slot > 1 || !operation) return ESP_ERR_INVALID_ARG;
    if (!companion_timer) companion_timer = lv_timer_create(companion_refresh, 250, NULL);
    if (!companion_timer) return ESP_ERR_NO_MEM;
    companion_slot_t *s = &navigation;
    if (strcmp(operation, "ack") == 0) {
        if (action_count && actions[0].id == frame) {
            --action_count;
            memmove(actions, actions + 1, action_count * sizeof(actions[0]));
        }
        return ESP_OK;
    }
    if (strcmp(operation, "select") == 0) {
        return esp_bms_lvgl_ui_set_page(slot == 0 ? ESP_BMS_LVGL_PAGE_MUSIC : ESP_BMS_LVGL_PAGE_NAVIGATION, true);
    }
    if (strcmp(operation, "clear") == 0) {
        if (slot == 0) music_rows_clear();
        else companion_clear(s);
        set_music_page(&s_ui.last_snapshot);
        return ESP_OK;
    }
    if (strcmp(operation, "ping") == 0) {
        const uint32_t now = lv_tick_get();
        music_rows_expire(now);
        if (slot == 0) {
            if (music_rows.shown_track) music_rows.seen = now;
        } else {
            s->seen = now;
        }
        last_contact = now;
        contact_seen = true;
        return ESP_OK;
    }
    if (slot == 0) return ESP_ERR_INVALID_ARG;
    if (strcmp(operation, "begin") == 0) {
        if (width < 2 || (width & 1U) || width > 480 || height < 1 || height > 480 ||
            (size_t)width * height > COMPANION_MAX_IMAGE_PIXELS) return ESP_ERR_INVALID_ARG;
        /* 音乐和导航的图像缓存互斥。 */
        music_rows_clear();
        free(s->pending);
        s->pending = calloc(1, sizeof(palette) + (size_t)width * height / 2U);
        if (!s->pending) return ESP_ERR_NO_MEM;
        memcpy(s->pending, palette, sizeof(palette));
        s->width = width; s->height = height; s->frame = frame;
        s->display_width = s_ui.width;
        s->display_height = s_ui.height;
        s->last_chunk = lv_tick_get();
        s->decoder = (esp_bms_companion_decoder_t){
            .pixels = s->pending + sizeof(palette), .capacity = (size_t)width * height / 2U,
            .count = (size_t)width * height,
        };
        return ESP_OK;
    }
    if (strcmp(operation, "commit") == 0) {
        return companion_commit(s, frame);
    }
    if (!s->pending || frame != s->frame) return ESP_ERR_INVALID_STATE;
    if (strcmp(operation, "chunk") == 0) {
        if (!esp_bms_companion_decode(&s->decoder, offset, data, length)) return ESP_ERR_INVALID_ARG;
        s->last_chunk = lv_tick_get();
        return ESP_OK;
    }
    return ESP_ERR_INVALID_ARG;
}

import os
import re
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

from test_cast_i80_present import definition


ROOT = Path(__file__).resolve().parents[1]
BRIDGE_PATH = ROOT / 'components/esp_bms_lvgl_bridge/esp_bms_lvgl_bridge.c'
DISPLAY_PATH = ROOT / 'components/esp_bms_display_service/esp_bms_display_service.c'
UI_PATH = ROOT / 'components/esp_bms_lvgl_ui/esp_bms_lvgl_ui.c'

STUBS = r'''
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define TOUCH_CALIBRATION_VERSION 1U
#define TOUCH_CALIBRATION_POINT_COUNT 4U
#define GPIO_NUM_NC -1
#define ESP_LOGI(...) ((void)0)

typedef enum {
    ESP_BMS_DISPLAY_ROTATION_PORTRAIT,
    ESP_BMS_DISPLAY_ROTATION_LANDSCAPE,
    ESP_BMS_DISPLAY_ROTATION_INVERTED_PORTRAIT,
    ESP_BMS_DISPLAY_ROTATION_INVERTED_LANDSCAPE,
} esp_bms_display_rotation_t;
typedef struct {
    uint16_t x, y, strength;
    uint8_t track_id;
} esp_lcd_touch_point_data_t;
typedef struct {
    uint16_t physical_width, physical_height;
    bool touch_swap_xy, touch_mirror_x, touch_mirror_y, touch_use_irq;
    int pin_touch_reset, pin_touch_irq, touch_reset_level, touch_irq_level;
} esp_bms_lvgl_bridge_config_t;
typedef struct {
    uint16_t x_max, y_max;
    int rst_gpio_num, int_gpio_num;
    struct { int reset, interrupt; } levels;
    struct { bool swap_xy, mirror_x, mirror_y; } flags;
} esp_lcd_touch_config_t;
typedef struct {
    uint8_t version;
    int32_t x_min, x_max, y_min, y_max;
} touch_calibration_t;

static bool s_touch_base_swap_xy, s_touch_base_mirror_x, s_touch_base_mirror_y;
static uint16_t s_touch_raw_width, s_touch_raw_height;
static esp_bms_display_rotation_t s_rotation;
static touch_calibration_t s_touch_calibration;
static bool s_touch_calibration_valid;

enum { ESP_BMS_LVGL_NATIVE_GESTURE_NONE };
static int s_pending_native_gesture;
static int touch_device, touch_indev;
static int *s_touch = &touch_device, *s_touch_indev = &touch_indev;
static bool s_touch_wait_for_release, s_touch_was_pressed, s_cast_touch_hold_valid, s_cast_mode;
static struct { bool pressed; } s_touch_filter;
static unsigned indev_resets, forced_reads;
static void touch_filter_reset(void) { s_touch_filter.pressed = false; }
static void lv_indev_reset(int *indev, void *obj)
{
    assert(indev == s_touch_indev && !obj);
    ++indev_resets;
}
static bool esp_lv_adapter_touch_notify_interrupt(int *indev)
{
    assert(indev == s_touch_indev);
    ++forced_reads;
    return true;
}
'''

CHECKS = r'''
static void check_point(uint16_t raw_x, uint16_t raw_y,
                        uint16_t landscape_x, uint16_t landscape_y, bool corrected)
{
    const uint16_t expected[4][2] = {
        {319 - landscape_y, landscape_x},
        {landscape_x, landscape_y},
        {landscape_y, 479 - landscape_x},
        {479 - landscape_x, 319 - landscape_y},
    };
    for (int rotation = 0; rotation < 4; ++rotation) {
        s_rotation = rotation;
        esp_lcd_touch_point_data_t point = {raw_x, raw_y, 913, 4};
        touch_map_points_to_display(&point, 1);
        assert(abs(point.x - expected[rotation][0]) <= (corrected ? 1 : 0));
        assert(abs(point.y - expected[rotation][1]) <= (corrected ? 1 : 0));
        assert(point.strength == 913 && point.track_id == 4);
        if (!corrected) {
            int32_t canonical_x, canonical_y;
            touch_display_to_canonical(point.x, point.y, &canonical_x, &canonical_y);
            assert(canonical_x == raw_x && canonical_y == raw_y);
        }
    }
}

int main(void)
{
    esp_bms_lvgl_bridge_config_t config = { .physical_width = 320, .physical_height = 480 };
    // All board mount flag combinations must compose with the same 90/180-degree rotations.
    for (unsigned flags = 0; flags < 8; ++flags) {
        config.touch_swap_xy = (flags & 1) != 0;
        config.touch_mirror_x = (flags & 2) != 0;
        config.touch_mirror_y = (flags & 4) != 0;
        const esp_lcd_touch_config_t driver = make_touch_config(&config);
        assert(!driver.flags.swap_xy && !driver.flags.mirror_x && !driver.flags.mirror_y);
        const uint16_t width = config.touch_swap_xy ? 320 : 480;
        const uint16_t height = config.touch_swap_xy ? 480 : 320;
        assert(driver.x_max == width && driver.y_max == height);
        const uint16_t probes[3][2] = {{0, 0}, {width - 1, height - 1}, {71, 223}};
        for (unsigned i = 0; i < 3; ++i) {
            const uint16_t x = probes[i][0];
            const uint16_t y = probes[i][1];
            const uint16_t bx = config.touch_mirror_x ? width - 1 - x : x;
            const uint16_t by = config.touch_mirror_y ? height - 1 - y : y;
            check_point(x, y, config.touch_swap_xy ? by : bx, config.touch_swap_xy ? bx : by, false);
        }
    }

    // FT6336 PCB mount. Fit four samples in reversed portrait, reuse calibration in every direction.
    config.touch_swap_xy = true;
    config.touch_mirror_x = true;
    config.touch_mirror_y = false;
    (void)make_touch_config(&config);
    s_rotation = ESP_BMS_DISPLAY_ROTATION_INVERTED_PORTRAIT;
    int32_t observed_x[4], observed_y[4], target_x[4], target_y[4];
    const uint16_t display_corners[4][2] = {{40, 50}, {280, 50}, {280, 429}, {40, 429}};
    for (unsigned i = 0; i < 4; ++i) {
        touch_display_to_canonical(display_corners[i][0], display_corners[i][1],
                                   &target_x[i], &target_y[i]);
        uint16_t observed_display_x, observed_display_y;
        touch_canonical_to_display(target_x[i] + 9, target_y[i] - 7,
                                   &observed_display_x, &observed_display_y);
        touch_display_to_canonical(observed_display_x, observed_display_y,
                                   &observed_x[i], &observed_y[i]);
    }
    s_touch_calibration.version = TOUCH_CALIBRATION_VERSION;
    assert(touch_calibration_axis(observed_x, target_x, 319,
                                  &s_touch_calibration.x_min, &s_touch_calibration.x_max));
    assert(touch_calibration_axis(observed_y, target_y, 479,
                                  &s_touch_calibration.y_min, &s_touch_calibration.y_max));
    assert(touch_calibration_valid(&s_touch_calibration));
    s_touch_calibration_valid = true;
    check_point(80, 216, 223, 248, true);
    // A persisted V1 calibration from earlier firmware still uses the controller axes.
    s_touch_calibration = (touch_calibration_t){1, 9, 329, -7, 473};
    assert(touch_calibration_valid(&s_touch_calibration));
    check_point(80, 216, 223, 248, true);
    // Bad controller coordinates clamp before mirroring rather than wrapping as uint16_t.
    s_touch_calibration_valid = false;
    s_rotation = ESP_BMS_DISPLAY_ROTATION_LANDSCAPE;
    esp_lcd_touch_point_data_t outlier = {65535, 65535, 0, 0};
    touch_map_points_to_display(&outlier, 1);
    assert(outlier.x == 479 && outlier.y == 0);

    // Old LVGL press, cast point and pending gesture cannot survive an orientation change.
    s_touch_filter.pressed = s_touch_was_pressed = s_cast_touch_hold_valid = true;
    s_pending_native_gesture = 3;
    reset_touch_after_rotation();
    assert(s_touch_wait_for_release && !s_touch_filter.pressed && !s_touch_was_pressed);
    assert(!s_cast_touch_hold_valid && s_pending_native_gesture == ESP_BMS_LVGL_NATIVE_GESTURE_NONE);
    assert(indev_resets == 1 && forced_reads == 1);
    s_cast_mode = true;
    s_cast_touch_hold_valid = true;
    reset_touch_after_rotation();
    assert(!s_cast_touch_hold_valid && indev_resets == 1 && forced_reads == 1);
    return 0;
}
'''


class TouchRotationTest(unittest.TestCase):
    def test_controller_axes_rotation_calibration_and_cache_reset(self):
        compiler = shutil.which(os.environ.get('CC', 'cc')) or shutil.which('gcc')
        if not compiler:
            self.skipTest('C compiler unavailable')
        source = BRIDGE_PATH.read_text(encoding='utf-8')
        names = (
            'clamp_coordinate', 'touch_rotation_flags', 'touch_display_to_canonical',
            'touch_canonical_to_display', 'touch_calibration_valid', 'touch_calibration_map',
            'touch_map_points_to_display', 'touch_calibration_axis', 'make_touch_config',
            'reset_touch_after_rotation',
        )
        firmware = '\n'.join(definition(source, name) for name in names)
        with tempfile.TemporaryDirectory() as folder:
            test = Path(folder) / 'touch_rotation.c'
            binary = test.with_suffix('.exe' if os.name == 'nt' else '')
            test.write_text(STUBS + firmware + CHECKS, encoding='utf-8')
            subprocess.run([compiler, '-std=c11', '-Wall', '-Wextra', '-Werror', str(test),
                            '-o', str(binary)], check=True, timeout=10)
            subprocess.run([str(binary)], check=True, timeout=5)

    def test_both_live_touch_paths_apply_the_active_orientation(self):
        bridge = BRIDGE_PATH.read_text(encoding='utf-8')
        for name in ('touch_read_with_diagnostics', 'esp_bms_lvgl_bridge_read_cast_touch'):
            reader = definition(bridge, name)
            self.assertLess(reader.index('esp_lcd_touch_get_data('),
                            reader.index('touch_map_points_to_display('))
        setter = definition(bridge, 'esp_bms_lvgl_bridge_set_rotation')
        self.assertLess(setter.index('s_rotation = rotation;'),
                        setter.index('reset_touch_after_rotation();'))

    def test_successful_orientation_change_discards_an_active_calibration(self):
        source = DISPLAY_PATH.read_text(encoding='utf-8')
        case = source.split('case ESP_BMS_DISPLAY_SERVICE_COMMAND_SET_ROTATION:', 1)[1]
        case = case.split('case ESP_BMS_DISPLAY_SERVICE_COMMAND_REMOTE_ACTION:', 1)[0]
        self.assertRegex(case, re.compile(
            r'if \(ret == ESP_OK\).*?s_service.current_rotation != rotation\).*?'
            r'esp_bms_lvgl_bridge_cancel_touch_calibration\(\);.*?'
            r'esp_bms_lvgl_ui_touch_calibration_result\(false\)', re.S))
        result = definition(UI_PATH.read_text(encoding='utf-8'),
                            'esp_bms_lvgl_ui_touch_calibration_result')
        self.assertIn('settings_calibration_start_timer_cancel()', result)
        self.assertIn('ESP_BMS_LVGL_ACTION_START_TOUCH_CALIBRATION', result)
        self.assertIn('ESP_BMS_LVGL_ACTION_ADD_TOUCH_CALIBRATION_SAMPLE', result)
        self.assertIn('memset(&s_ui.pending_event, 0, sizeof(s_ui.pending_event))', result)


if __name__ == '__main__':
    unittest.main()

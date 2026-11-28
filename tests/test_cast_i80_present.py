import os
import re
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path


BRIDGE = (
    Path(__file__).resolve().parents[1]
    / "components/esp_bms_lvgl_bridge/esp_bms_lvgl_bridge.c"
)


def definition(source, name):
    match = re.search(rf"^[^\n]+\b{name}\([^;]*?\)\n\{{.*?^\}}", source, re.M | re.S)
    if not match:
        raise AssertionError(f"missing definition: {name}")
    return match.group()


DMA_STUBS = r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

typedef int esp_err_t;
typedef void *esp_lcd_panel_handle_t;
typedef void *esp_lcd_panel_io_handle_t;
typedef void esp_lcd_panel_io_event_data_t;
typedef void lv_display_t;
typedef unsigned BaseType_t;
typedef unsigned TickType_t;
typedef TickType_t TimeOut_t;
#define ESP_OK 0
#define ESP_ERR_INVALID_ARG 1
#define ESP_ERR_INVALID_SIZE 2
#define ESP_ERR_INVALID_STATE 3
#define ESP_ERR_TIMEOUT 4
#define ESP_FAIL 5
#define pdTRUE 1
#define pdFALSE 0
#define IRAM_ATTR
#define pdMS_TO_TICKS(ms) (ms)
#define portENTER_CRITICAL(lock) ((void)(lock))
#define portEXIT_CRITICAL(lock) ((void)(lock))
#define portENTER_CRITICAL_ISR(lock) ((void)(lock))
#define portEXIT_CRITICAL_ISR(lock) ((void)(lock))
#define ESP_RETURN_ON_FALSE(test, error, ...) do { if (!(test)) return (error); } while (0)
#define ESP_RETURN_ON_ERROR(call, ...) do { int err = (call); if (err) return err; } while (0)

static unsigned s_i80_trans_in_flight;
static int s_i80_trans_lock;
static int s_i80_trans_done_sem = 1;
static lv_display_t *s_display;
static const size_t s_i80_draw_buffer_bytes = 12;
static uint16_t bounce[2][6];
static void *s_i80_draw_buffer[I80_BOUNCE_BUFFER_COUNT] = {bounce[0], bounce[1]};

static TickType_t ticks;
static bool signal_ready;
static bool complete_early;
static bool complete_on_wait;
static bool fail_submit;
static unsigned take_calls;
static unsigned submitted_rows;
static const uint16_t *active_buffer;
static uint16_t active_first_pixel;

static bool i80_color_trans_done(esp_lcd_panel_io_handle_t panel_io,
                                esp_lcd_panel_io_event_data_t *edata, void *user_ctx);

static void complete_transfer(void)
{
    assert(active_buffer && *active_buffer == active_first_pixel);
    active_buffer = NULL;
    i80_color_trans_done(NULL, NULL, NULL);
}

static void xSemaphoreGiveFromISR(int semaphore, BaseType_t *yield)
{
    assert(semaphore);
    (void)yield;
    signal_ready = true;
}

static bool esp_lv_adapter_display_notify_color_trans_done_from_isr(lv_display_t *display)
{
    (void)display;
    return false;
}

static void vTaskSetTimeOutState(TimeOut_t *last_tick)
{
    *last_tick = ticks;
}

static BaseType_t xTaskCheckForTimeOut(TimeOut_t *last_tick, TickType_t *remaining)
{
    TickType_t elapsed = ticks - *last_tick;
    if (elapsed >= *remaining) return pdTRUE;
    *remaining -= elapsed;
    *last_tick = ticks;
    return pdFALSE;
}

static BaseType_t xSemaphoreTake(int semaphore, TickType_t remaining)
{
    assert(semaphore);
    ++take_calls;
    if (!signal_ready && complete_on_wait && active_buffer) complete_transfer();
    if (signal_ready) {
        signal_ready = false;
        return pdTRUE;
    }
    ticks += remaining;
    return pdFALSE;
}

static void lv_draw_sw_rgb565_swap(uint16_t *pixels, unsigned count)
{
    for (unsigned index = 0; index < count; ++index) {
        pixels[index] = (uint16_t)((pixels[index] << 8) | (pixels[index] >> 8));
    }
}

static esp_err_t esp_lcd_panel_draw_bitmap(esp_lcd_panel_handle_t panel,
                                          int x_start, int y_start, int x_end, int y_end,
                                          const uint16_t *pixels)
{
    (void)panel;
    assert(x_start == 0 && x_end == 3 && y_start == (int)submitted_rows);
    assert(pixels[0] == (submitted_rows * 3U + 1U) << 8);
    if (active_buffer) {
        assert(active_buffer != pixels);
        complete_transfer();
    }
    if (fail_submit) return ESP_FAIL;
    submitted_rows = (unsigned)y_end;
    active_buffer = pixels;
    active_first_pixel = pixels[0];
    if (complete_early) complete_transfer();
    return ESP_OK;
}
"""

DMA_CASES = r"""
int main(void)
{
    uint16_t pixels[15];
    for (unsigned i = 0; i < 15; ++i) pixels[i] = (uint16_t)(i + 1);

    /* ISR retires a transfer even when it runs before the driver call returns. */
    complete_early = true;
    assert(i80_draw_bitmap_full_frame(NULL, NULL, 0, 0, 3, 5, pixels, NULL) == ESP_OK);
    assert(submitted_rows == 5 && i80_trans_pending() == 0 && ticks == 0);

    /* Two bounce buffers keep their contents through DMA. A leftover completion
       signal must not be mistaken for the active tail completing. */
    complete_early = false;
    complete_on_wait = true;
    submitted_rows = 0;
    assert(i80_draw_bitmap_full_frame(NULL, NULL, 0, 0, 3, 5, pixels, NULL) == ESP_OK);
    assert(submitted_rows == 5 && i80_trans_pending() == 1);
    assert(active_buffer == bounce[0]);
    take_calls = 0;
    assert(i80_wait_for_transfers(0U) == ESP_OK);
    assert(take_calls == 2 && i80_trans_pending() == 0 && ticks == 0);

    /* A missing completion times out without touching the buffer. */
    submitted_rows = 0;
    assert(i80_draw_bitmap_swap(NULL, NULL, 0, 0, 3, 2, pixels, NULL) == ESP_OK);
    complete_on_wait = false;
    assert(i80_draw_bitmap_swap(NULL, NULL, 0, 2, 3, 4, pixels + 6, NULL) == ESP_ERR_TIMEOUT);
    assert(active_buffer == bounce[0] && *active_buffer == active_first_pixel);
    assert(ticks == I80_TRANS_DONE_WAIT_MS && submitted_rows == 2);
    complete_transfer();

    /* Rejected submissions leave no transfer registered and can be retried. */
    submitted_rows = 0;
    fail_submit = true;
    assert(i80_draw_bitmap_swap(NULL, NULL, 0, 0, 3, 2, pixels, NULL) == ESP_FAIL);
    assert(i80_trans_pending() == 0);
    fail_submit = false;
    complete_on_wait = true;
    s_i80_draw_buffer[1] = NULL;
    assert(i80_draw_bitmap_full_frame(NULL, NULL, 0, 0, 3, 5, pixels, NULL) == ESP_OK);
    assert(i80_wait_for_transfers(0U) == ESP_OK && submitted_rows == 5);
    return 0;
}
"""


class CastI80PresentTest(unittest.TestCase):
    def test_frame_waits_for_i80_tail_and_retains_spi_strip_path(self):
        present = definition(BRIDGE.read_text(encoding="utf-8"), "esp_bms_lvgl_bridge_present_jpeg")
        self.assertLess(present.index("i80_draw_bitmap_full_frame("),
                        present.index("i80_wait_for_transfers(0U)"))
        self.assertIn("present_cast_strips(expected_width, expected_height)", present)

    def test_i80_transfer_completion_and_buffer_reuse(self):
        compiler = os.environ.get("CC") or shutil.which("gcc") or shutil.which("clang")
        if not compiler:
            self.skipTest("requires GCC or Clang")
        source = BRIDGE.read_text(encoding="utf-8")
        constants = re.findall(r"^#define (?:I80_TRANS_DONE_WAIT_MS|I80_BOUNCE_BUFFER_COUNT) .*", source, re.M)
        functions = [definition(source, name) for name in (
            "i80_trans_pending", "i80_trans_started", "i80_color_trans_done",
            "i80_wait_for_transfers", "i80_submit_bitmap", "i80_draw_bitmap_swap",
            "i80_draw_bitmap_full_frame",
        )]
        with tempfile.TemporaryDirectory() as folder:
            test = Path(folder) / "cast_i80.c"
            binary = Path(folder) / ("cast_i80.exe" if os.name == "nt" else "cast_i80")
            test.write_text("\n".join([*constants, DMA_STUBS, *functions, DMA_CASES]), encoding="utf-8")
            subprocess.run([compiler, "-std=c11", "-Wall", "-Wextra", "-Werror", str(test),
                            "-o", str(binary)], check=True, timeout=30)
            subprocess.run([str(binary)], check=True, timeout=5)


if __name__ == "__main__":
    unittest.main()

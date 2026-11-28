"""热点手动启停及与 BLE 广播并行的回归测试。"""

import re
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

from test_ble_scan_source_contract import ROOT, function_body


RUNTIME = ROOT / "components/esp_bms_idf_runtime/esp_bms_idf_runtime.c"


class HotspotLifecycleTest(unittest.TestCase):
    def test_idle_never_stops_hotspot_but_manual_toggle_does(self):
        source = function_body(ROOT / "main/idf_main.c", "app_main")
        self.assertNotIn("setup_ap_idle_elapsed_ms", source)
        self.assertRegex(
            source,
            r"const bool should_stop_setup_services\s*=\s*"
            r"action == ESP_BMS_LVGL_ACTION_ENABLE_WIFI_REPROVISIONING\s*&&\s*"
            r"setup_ap_enabled\s*&&\s*\(setup_ap_started \|\| http_server_started\);",
        )
        self.assertRegex(
            source,
            r"if \(should_stop_setup_services\)\s*\{[^}]*"
            r"esp_bms_module_registry_stop_setup_services\(&runtime\);",
        )

    def test_background_advertising_never_stops_setup_services(self):
        source = function_body(RUNTIME, "esp_bms_idf_runtime_start_bluetooth_advertising")
        self.assertNotIn("stop_setup_services", source)

    def test_ble_cold_start_waits_for_heap_during_hotspot_session(self):
        compiler = shutil.which("gcc") or shutil.which("clang") or shutil.which("cc")
        if compiler is None:
            self.skipTest("需要主机 C 编译器")
        tick = function_body(RUNTIME, "esp_bms_idf_runtime_tick")
        block = re.search(
            r"    if \(RUNTIME_FLAG\(runtime, BLUETOOTH_ADVERTISE_REQUESTED\) &&\n"
            r".*?\n    \}\n#endif", tick, re.S,
        )
        self.assertIsNotNone(block)
        limit = re.search(r"^#define BLE_HOST_MIN_INTERNAL_FREE_BYTES .+$",
                          RUNTIME.read_text(encoding="utf-8"), re.M)
        self.assertIsNotNone(limit)
        harness = limit.group() + r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
typedef int esp_err_t;
enum { ESP_OK, ESP_ERR_INVALID_STATE };
enum { BLUETOOTH_ADVERTISE_REQUESTED, BLUETOOTH_ADVERTISING, BLUETOOTH_CONNECTED,
       BMS_SCAN_REQUESTED, SETUP_AP_STARTED, HTTP_SERVER_STARTED, BLE_HOST_READY, FLAG_COUNT };
typedef struct { bool flags[FLAG_COUNT]; uint16_t bluetooth_conn_handle; } runtime_t;
#define RUNTIME_FLAG(runtime, flag) ((runtime)->flags[flag])
#define MALLOC_CAP_INTERNAL 1U
#define MALLOC_CAP_8BIT 2U
#define ESP_LOGW(...) ((void)0)
static unsigned free_heap = 8U * 1024U;
static unsigned advertising_starts;
static unsigned heap_caps_get_free_size(unsigned caps)
{
    assert(caps == (MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
    return free_heap;
}
static esp_err_t esp_bms_idf_runtime_start_bluetooth_advertising(runtime_t *runtime)
{
    assert(RUNTIME_FLAG(runtime, BLUETOOTH_ADVERTISE_REQUESTED));
    advertising_starts++;
    return ESP_OK;
}
static bool tick(runtime_t *runtime)
{
    bool changed = false;
""" + block.group().removesuffix("\n#endif") + r"""
    return changed;
}
int main(void)
{
    runtime_t runtime = { .bluetooth_conn_handle = UINT16_MAX };
    runtime.flags[BLUETOOTH_ADVERTISE_REQUESTED] = true;
    assert(heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT) == free_heap);
    runtime.flags[SETUP_AP_STARTED] = true;
    assert(!tick(&runtime) && advertising_starts == 0);
    runtime.flags[SETUP_AP_STARTED] = false;
    runtime.flags[HTTP_SERVER_STARTED] = true;
    assert(!tick(&runtime) && advertising_starts == 0);

    runtime.flags[BLE_HOST_READY] = true;
    assert(tick(&runtime) && advertising_starts == 1);
    runtime.flags[BLE_HOST_READY] = false;
    free_heap = BLE_HOST_MIN_INTERNAL_FREE_BYTES;
    assert(tick(&runtime) && advertising_starts == 2);

    free_heap = 8U * 1024U;
    runtime.flags[HTTP_SERVER_STARTED] = false;
    assert(tick(&runtime) && advertising_starts == 3);
    return 0;
}
"""
        with tempfile.TemporaryDirectory() as directory:
            source = Path(directory) / "hotspot.c"
            executable = source.with_suffix(".exe")
            source.write_text(harness, encoding="utf-8")
            subprocess.run(
                [compiler, "-std=c11", "-Wall", "-Wextra", "-Werror",
                 str(source), "-o", str(executable)], check=True, timeout=60,
            )
            result = subprocess.run([str(executable)], capture_output=True, text=True, timeout=60)
            self.assertEqual(result.returncode, 0, result.stderr)

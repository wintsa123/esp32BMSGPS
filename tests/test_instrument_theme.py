"""Exercise the firmware theme HTTP/NVS flow with an in-memory flash substitute."""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
RUNTIME = ROOT / 'components/esp_bms_idf_runtime'
CONTRACT = ROOT / 'components/esp_bms_lvgl_contract/include'

HARNESS = r'''
#include "esp_bms_instrument_theme_package.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

#define ESP_OK 0
#define ESP_ERR_NVS_NOT_FOUND 1
#define ESP_FAIL 2
#define HTTP_GET 1
#define HTTP_POST 2
#define NVS_READWRITE 1
#define pdTRUE 1
#define pdMS_TO_TICKS(x) (x)
#define SETUP_AP_NVS_NAMESPACE "esp_bms"
#define INSTRUMENT_THEME_NVS_KEY "inst_theme"
#define ESP_LOGW(...) ((void)0)
#define ESP_RETURN_ON_ERROR(x, ...) do { if ((x) != ESP_OK) return ESP_FAIL; } while (0)

typedef int esp_err_t;
typedef int nvs_handle_t;
typedef int *SemaphoreHandle_t;
typedef struct {
    int method;
    size_t content_len;
    const uint8_t *body;
    char response[64];
} httpd_req_t;
typedef struct {
    struct { esp_bms_instrument_theme_t instrument_theme; } snapshot;
    esp_bms_instrument_theme_t committed_instrument_theme;
    bool instrument_theme_dirty;
    SemaphoreHandle_t http_pending_lock;
} esp_bms_idf_runtime_t;

enum { SIZE = ESP_BMS_INSTRUMENT_THEME_PACKAGE_SIZE };
static uint8_t stored[SIZE], staged[SIZE];
static size_t stored_size, staged_size;
static bool fail_commit;
static int lock;

static int nvs_get_blob(int handle, const char *key, void *data, size_t *size)
{
    (void)handle;
    assert(strcmp(key, INSTRUMENT_THEME_NVS_KEY) == 0 && *size >= stored_size);
    memcpy(data, stored, stored_size);
    *size = stored_size;
    return stored_size ? ESP_OK : ESP_ERR_NVS_NOT_FOUND;
}
static int nvs_open(const char *ns, int mode, int *handle)
{
    assert(strcmp(ns, SETUP_AP_NVS_NAMESPACE) == 0 && mode == NVS_READWRITE);
    *handle = 1;
    return ESP_OK;
}
static int nvs_erase_key(int handle, const char *key)
{
    assert(handle && strcmp(key, INSTRUMENT_THEME_NVS_KEY) == 0);
    staged_size = 0;
    return stored_size ? ESP_OK : ESP_ERR_NVS_NOT_FOUND;
}
static int nvs_set_blob(int handle, const char *key, const void *data, size_t size)
{
    assert(handle && strcmp(key, INSTRUMENT_THEME_NVS_KEY) == 0 && size == SIZE);
    memcpy(staged, data, size);
    staged_size = size;
    return ESP_OK;
}
static int nvs_commit(int handle)
{
    assert(handle);
    if (fail_commit) return ESP_FAIL;
    memcpy(stored, staged, staged_size);
    stored_size = staged_size;
    return ESP_OK;
}
static void nvs_close(int handle) { assert(handle); }
static int xSemaphoreTake(int *mutex, int timeout) { assert(mutex && timeout); return pdTRUE; }
static void xSemaphoreGive(int *mutex) { assert(mutex); }
static size_t httpd_req_get_hdr_value_len(httpd_req_t *req, const char *name)
{
    (void)req; assert(strcmp(name, "Origin") == 0); return 0;
}
static int httpd_req_get_hdr_value_str(httpd_req_t *req, const char *name, char *out, size_t size)
{
    (void)req; assert(strcmp(name, "Content-Type") == 0);
    snprintf(out, size, "application/octet-stream");
    return ESP_OK;
}
static int httpd_resp_set_hdr(httpd_req_t *req, const char *name, const char *value)
{
    (void)req; assert(strcmp(name, "Cache-Control") == 0 && strcmp(value, "no-store") == 0);
    return ESP_OK;
}
static int runtime_http_read_body(httpd_req_t *req, char *out, size_t size)
{
    assert(req->content_len < size);
    if (req->content_len) memcpy(out, req->body, req->content_len);
    return ESP_OK;
}
static int runtime_http_send_text(httpd_req_t *req, const char *status, const char *message)
{
    (void)req; (void)message; return atoi(status);
}
static int runtime_http_send_json(httpd_req_t *req, const char *json)
{
    snprintf(req->response, sizeof(req->response), "%s", json);
    return 200;
}
'''

CHECKS = r'''
int main(void)
{
    uint8_t package[SIZE] = {
        'B','M','S','T', 1, 1, 0xdc, 0x05,
        's','1','0','0','0','r','r', 0,0,0,0,0,
        0x01,0x02,0x03, 0xf1,0xf2,0xf3, 0x44,0x55,0x66, 0xfe,0x55,0x00,
    };
    esp_bms_idf_runtime_t runtime = {.http_pending_lock = &lock};
    runtime_load_instrument_theme(&runtime, 1);
    assert(runtime.snapshot.instrument_theme.layout == ESP_BMS_INSTRUMENT_LAYOUT_DEFAULT);
    httpd_req_t req = {.method = HTTP_POST, .body = package, .content_len = SIZE};
    assert(runtime_http_instrument_theme_handler(&req, &runtime) == 200);
    assert(strcmp(req.response, "{\"active\":\"s1000rr\"}") == 0 && runtime.instrument_theme_dirty);

    runtime = (esp_bms_idf_runtime_t){.http_pending_lock = &lock};
    runtime_load_instrument_theme(&runtime, 1);
    assert(strcmp(runtime.snapshot.instrument_theme.id, "s1000rr") == 0);
    assert(runtime.snapshot.instrument_theme.layout == ESP_BMS_INSTRUMENT_LAYOUT_ARC);
    assert(runtime.snapshot.instrument_theme.animation_ms == 1500U);
    assert(runtime.snapshot.instrument_theme.foreground_rgb == 0xf1f2f3U);

    package[5] = 3;
    assert(runtime_http_instrument_theme_handler(&req, &runtime) == 400);
    assert(!runtime.instrument_theme_dirty);
    fail_commit = true;
    req.content_len = 0;
    assert(runtime_http_instrument_theme_handler(&req, &runtime) == 503);
    assert(!runtime.instrument_theme_dirty && stored_size == SIZE);
    req.method = HTTP_GET;
    assert(runtime_http_instrument_theme_handler(&req, &runtime) == 200);
    assert(strcmp(req.response, "{\"active\":\"s1000rr\"}") == 0);

    fail_commit = false;
    req.method = HTTP_POST;
    assert(runtime_http_instrument_theme_handler(&req, &runtime) == 200);
    assert(strcmp(req.response, "{\"active\":\"default\"}") == 0);
    runtime = (esp_bms_idf_runtime_t){.http_pending_lock = &lock};
    runtime_load_instrument_theme(&runtime, 1);
    assert(runtime.snapshot.instrument_theme.layout == ESP_BMS_INSTRUMENT_LAYOUT_DEFAULT);
    return 0;
}
'''


class InstrumentThemeTest(unittest.TestCase):
    def test_install_reload_reject_restore_and_reload(self):
        runtime = (RUNTIME / 'esp_bms_idf_runtime.c').read_text(encoding='utf-8')
        load = runtime[runtime.index('static void runtime_load_instrument_theme('):
                       runtime.index('esp_err_t esp_bms_idf_runtime_load_display_settings(')]
        http = runtime[runtime.index('static esp_err_t runtime_http_instrument_theme_handler('):
                       runtime.index('esp_err_t esp_bms_idf_runtime_http_api_handler(')]
        with tempfile.TemporaryDirectory() as temp:
            source = Path(temp) / 'test.c'
            executable = Path(temp) / ('test.exe' if os.name == 'nt' else 'test')
            source.write_text('#include <stdlib.h>\n' + HARNESS + load + http + CHECKS, encoding='utf-8')
            subprocess.run([os.environ.get('CC', 'cc'), '-std=c11', '-Wall', '-Wextra', '-Werror',
                            '-I', str(CONTRACT), '-I', str(RUNTIME), str(source),
                            str(RUNTIME / 'esp_bms_instrument_theme_package.c'), '-o', str(executable)],
                           check=True, timeout=45)
            subprocess.run([str(executable)], check=True, timeout=5)


if __name__ == '__main__':
    unittest.main()

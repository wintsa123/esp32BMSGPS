#include "esp_bms_reset_log.h"

#include "esp_app_desc.h"
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_rom_crc.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "nvs.h"
#include "nvs_flash.h"

#include <inttypes.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#define RESET_LOG_CAPACITY 8U
#define RESET_LOG_CHECKPOINT_US (5LL * 1000 * 1000)
#define RESET_LOG_SCHEMA 1U

static const char *TAG = "bms_reset_log";

// 仅保留定长诊断字段。已经归档的记录掉电后从 NVS 读取。
typedef struct {
    uint32_t uptime_s;
    uint32_t internal_min;
    char build[9];
    char stage[31];
    uint32_t crc;
} checkpoint_t;

typedef struct {
    uint32_t schema;
    uint32_t sequence;
    uint32_t reason;
    char build[9];
    checkpoint_t previous;
} reset_record_t;

#if CONFIG_SOC_RTC_FAST_MEM_SUPPORTED || CONFIG_SOC_RTC_SLOW_MEM_SUPPORTED
RTC_NOINIT_ATTR
#endif
static checkpoint_t s_checkpoint;
static int64_t s_next_checkpoint_us;
static esp_err_t s_flash_status = ESP_ERR_INVALID_STATE;
static reset_record_t s_history[RESET_LOG_CAPACITY];
static uint32_t s_latest;

static const char *reset_reason_name(uint32_t reason)
{
    switch (reason) {
    case ESP_RST_POWERON: return "POWERON";
    case ESP_RST_EXT: return "EXT";
    case ESP_RST_SW: return "SW";
    case ESP_RST_PANIC: return "PANIC";
    case ESP_RST_INT_WDT: return "INT_WDT";
    case ESP_RST_TASK_WDT: return "TASK_WDT";
    case ESP_RST_WDT: return "WDT";
    case ESP_RST_DEEPSLEEP: return "DEEPSLEEP";
    case ESP_RST_BROWNOUT: return "BROWNOUT";
    case ESP_RST_SDIO: return "SDIO";
    case ESP_RST_USB: return "USB";
    case ESP_RST_JTAG: return "JTAG";
    case ESP_RST_EFUSE: return "EFUSE";
    case ESP_RST_PWR_GLITCH: return "PWR_GLITCH";
    case ESP_RST_CPU_LOCKUP: return "CPU_LOCKUP";
    default: return "UNKNOWN";
    }
}

static uint32_t checkpoint_crc(const checkpoint_t *checkpoint)
{
    return esp_rom_crc32_le(RESET_LOG_SCHEMA, (const uint8_t *)checkpoint,
                           offsetof(checkpoint_t, crc));
}

void esp_bms_reset_log_checkpoint(const char *stage)
{
    const int64_t now_us = esp_timer_get_time();
    if (!stage && now_us < s_next_checkpoint_us) {
        return;
    }
    s_next_checkpoint_us = now_us + RESET_LOG_CHECKPOINT_US;
    if (stage) {
        snprintf(s_checkpoint.stage, sizeof(s_checkpoint.stage), "%s", stage);
    }
    s_checkpoint.uptime_s = (uint32_t)(now_us / 1000000);
    s_checkpoint.internal_min = heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    s_checkpoint.crc = checkpoint_crc(&s_checkpoint);
}

static esp_err_t archive_reset(reset_record_t *record)
{
    // 存储故障只影响诊断记录，启动流程继续执行。
    esp_err_t ret = nvs_flash_init();
    if (ret != ESP_OK) {
        return ret;
    }
    nvs_handle_t nvs;
    ret = nvs_open("reset_log", NVS_READWRITE, &nvs);
    if (ret != ESP_OK) {
        return ret;
    }
    char key[8];
    for (unsigned i = 0; i < RESET_LOG_CAPACITY; ++i) {
        snprintf(key, sizeof(key), "boot%u", i);
        reset_record_t saved;
        size_t size = sizeof(saved);
        const esp_err_t read_ret = nvs_get_blob(nvs, key, &saved, &size);
        if (read_ret == ESP_OK && size == sizeof(saved) && saved.schema == RESET_LOG_SCHEMA &&
            saved.sequence != 0 && saved.sequence % RESET_LOG_CAPACITY == i) {
            s_history[i] = saved;
            if (saved.sequence > s_latest) {
                s_latest = saved.sequence;
            }
        }
    }
    record->sequence = s_latest + 1U;
    const unsigned slot = record->sequence % RESET_LOG_CAPACITY;
    snprintf(key, sizeof(key), "boot%u", slot);
    ret = nvs_set_blob(nvs, key, record, sizeof(*record));
    if (ret == ESP_OK) {
        ret = nvs_commit(nvs);
    }
    nvs_close(nvs);
    if (ret == ESP_OK) {
        s_history[slot] = *record;
        s_latest = record->sequence;
    }
    return ret;
}

void esp_bms_reset_log_init(void)
{
    reset_record_t record = {
        .schema = RESET_LOG_SCHEMA,
        .reason = esp_reset_reason(),
    };
    if (record.reason != ESP_RST_POWERON && s_checkpoint.build[0] &&
        s_checkpoint.crc == checkpoint_crc(&s_checkpoint)) {
        record.previous = s_checkpoint;
    }
    memset(&s_checkpoint, 0, sizeof(s_checkpoint));
    esp_app_get_elf_sha256(record.build, sizeof(record.build));
    memcpy(s_checkpoint.build, record.build, sizeof(record.build));
    esp_bms_reset_log_checkpoint("app_start");

    s_flash_status = archive_reset(&record);
    ESP_LOGI(TAG, "boot=%" PRIu32 " reset=%s(%" PRIu32 ") build=%s prev_uptime_s=%" PRIu32
                  " prev_internal_min=%" PRIu32 " prev_stage=%s flash=%s",
             record.sequence, reset_reason_name(record.reason), record.reason, record.build,
             record.previous.uptime_s, record.previous.internal_min,
             record.previous.stage[0] ? record.previous.stage : "-", esp_err_to_name(s_flash_status));
}

void esp_bms_reset_log_print(void)
{
    unsigned count = 0;
    for (unsigned i = 0; i < RESET_LOG_CAPACITY; ++i) {
        count += s_history[i].sequence != 0;
    }

    // 用单行回复串口脚本，避免其他任务的运行日志插入记录中间。
    flockfile(stdout);
    printf("BMSUSB OK resetlog=%u flash=%s", count, esp_err_to_name(s_flash_status));
    for (unsigned i = 0; i < RESET_LOG_CAPACITY && i < s_latest; ++i) {
        const uint32_t sequence = s_latest - i;
        const reset_record_t *record = &s_history[sequence % RESET_LOG_CAPACITY];
        if (record->sequence != sequence) {
            continue;
        }
        printf(" [#%" PRIu32 " %s(%" PRIu32 ") build=%.8s", record->sequence,
               reset_reason_name(record->reason), record->reason, record->build);
        if (record->previous.build[0]) {
            printf(" prev_build=%.8s uptime_s=%" PRIu32 " internal_min=%" PRIu32 " stage=%.30s",
                   record->previous.build, record->previous.uptime_s,
                   record->previous.internal_min, record->previous.stage);
        } else {
            printf(" prev=unavailable");
        }
        putchar(']');
    }
    putchar('\n');
    funlockfile(stdout);
}

#include "esp_bms_usb_console.h"
#include "esp_bms_reset_log.h"
#include "sdkconfig.h"

#if CONFIG_ESP_CONSOLE_UART && CONFIG_ESP_CONSOLE_UART_NUM == 0
#define BMS_RESETLOG_UART_ENABLED 1
#include <fcntl.h>
#include <unistd.h>
#endif

#if CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG_ENABLED
#include "driver/usb_serial_jtag.h"
#include "driver/usb_serial_jtag_vfs.h"
#include "esp_bms_display_service.h"
#endif

#if BMS_RESETLOG_UART_ENABLED || CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG_ENABLED
#include "esp_log.h"

#include <stdio.h>
#include <string.h>

#define CONSOLE_READ_BUDGET 64U

typedef struct {
    char text[32];
    size_t length;
    bool discard;
} console_line_t;

static bool receive_byte(console_line_t *line, char byte)
{
    if (byte == '\r' || byte == '\n') {
        line->text[line->length] = '\0';
        return line->discard || line->length != 0;
    }
    if (!line->discard) {
        if (line->length == sizeof(line->text) - 1U || byte < ' ' || byte > '~') {
            line->discard = true;
        } else {
            line->text[line->length++] = byte;
        }
    }
    return false;
}
#endif

#if BMS_RESETLOG_UART_ENABLED
static int s_uart_fd = -1;
static console_line_t s_uart_line;
#endif

#if CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG_ENABLED
static bool s_usb_ready;
static console_line_t s_usb_line;

static void run_command(const char *command,
                        const esp_bms_idf_runtime_t *runtime,
                        esp_bms_lvgl_action_event_t *event)
{
    if (strcmp(command, "help") == 0) {
        puts("BMSUSB OK commands=help,status,ap on,ap off,ble on,page map,resetlog");
    } else if (strcmp(command, "resetlog") == 0) {
        esp_bms_reset_log_print();
    } else if (strcmp(command, "status") == 0) {
        printf("BMSUSB OK ap=%u http=%u clients=%u ble_advertising=%u ble_connected=%u gps_fix=%u\n",
               (unsigned)esp_bms_idf_runtime_flag_get(runtime, ESP_BMS_IDF_RUNTIME_FLAG_SETUP_AP_STARTED),
               (unsigned)esp_bms_idf_runtime_flag_get(runtime, ESP_BMS_IDF_RUNTIME_FLAG_HTTP_SERVER_STARTED),
               (unsigned)runtime->setup_ap_clients,
               (unsigned)esp_bms_idf_runtime_flag_get(runtime, ESP_BMS_IDF_RUNTIME_FLAG_BLUETOOTH_ADVERTISING),
               (unsigned)esp_bms_idf_runtime_flag_get(runtime, ESP_BMS_IDF_RUNTIME_FLAG_BLUETOOTH_CONNECTED),
               (unsigned)esp_bms_dashboard_snapshot_flag_get(&runtime->snapshot,
                                                             ESP_BMS_DASHBOARD_FLAG_GPS_FIX_VALID));
    } else if (strcmp(command, "ap on") == 0 || strcmp(command, "ap off") == 0) {
#if ESP_BMS_FEATURE_NETWORK
        const bool enabled = esp_bms_dashboard_snapshot_flag_get(&runtime->snapshot,
                                                                 ESP_BMS_DASHBOARD_FLAG_SETUP_AP_ENABLED);
        const bool requested = strcmp(command, "ap on") == 0;
        if (requested != enabled) {
            event->action = ESP_BMS_LVGL_ACTION_ENABLE_WIFI_REPROVISIONING;
            puts("BMSUSB OK ap=requested");
        } else {
            printf("BMSUSB OK ap=%s\n", enabled ? "on" : "off");
        }
#else
        puts("BMSUSB ERROR network_disabled");
#endif
    } else if (strcmp(command, "ble on") == 0) {
#if CONFIG_BT_NIMBLE_ENABLED
        if (!runtime->bms_ble_driver && !runtime->controller_ble_driver && !ESP_BMS_FEATURE_BLE_MEDIA_HID) {
            puts("BMSUSB ERROR ble_disabled");
            return;
        }
        const bool active = esp_bms_idf_runtime_flag_get(runtime, ESP_BMS_IDF_RUNTIME_FLAG_BLUETOOTH_CONNECTED) ||
                            esp_bms_idf_runtime_flag_get(runtime, ESP_BMS_IDF_RUNTIME_FLAG_BLUETOOTH_ADVERTISING);
        if (!active && !esp_bms_idf_runtime_flag_get(runtime, ESP_BMS_IDF_RUNTIME_FLAG_BLUETOOTH_ADVERTISE_REQUESTED)) {
            event->action = ESP_BMS_LVGL_ACTION_ENABLE_BLUETOOTH_ADVERTISING;
        }
        puts(active ? "BMSUSB OK ble=on" : "BMSUSB OK ble=requested");
#else
        puts("BMSUSB ERROR ble_disabled");
#endif
    } else if (strcmp(command, "page map") == 0) {
        const esp_bms_display_service_command_t display_command = {
            .kind = ESP_BMS_DISPLAY_SERVICE_COMMAND_SET_PAGE,
            .data.page = {.page = ESP_BMS_LVGL_PAGE_NAVIGATION, .animated = false},
        };
        const esp_err_t ret = esp_bms_display_service_submit_command(&display_command, 100U);
        if (ret == ESP_OK) {
            puts("BMSUSB OK page=map");
        } else {
            printf("BMSUSB ERROR page_map=%s\n", esp_err_to_name(ret));
        }
    } else {
        puts("BMSUSB ERROR unknown_command");
    }
}

#endif

void esp_bms_usb_console_init(void)
{
#if BMS_RESETLOG_UART_ENABLED
    // IDF 已注册 UART0 控制台，直接打开非阻塞读句柄。
    if (s_uart_fd < 0) {
        s_uart_fd = open("/dev/uart/0", O_RDONLY | O_NONBLOCK);
        if (s_uart_fd < 0) {
            ESP_LOGW("bms_usb", "open UART0 console failed");
        }
    }
#endif
#if CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG_ENABLED
    if (!usb_serial_jtag_is_driver_installed()) {
        usb_serial_jtag_driver_config_t config = USB_SERIAL_JTAG_DRIVER_CONFIG_DEFAULT();
        const esp_err_t ret = usb_serial_jtag_driver_install(&config);
        if (ret != ESP_OK) {
            ESP_LOGW("bms_usb", "install USB serial driver: %s", esp_err_to_name(ret));
            return;
        }
    }
    // 日志镜像和命令收发共用一套 USB 驱动，避免同时访问硬件 FIFO。
    usb_serial_jtag_vfs_use_driver();
    s_usb_ready = true;
#endif
}

void esp_bms_usb_console_poll_uart(void)
{
#if BMS_RESETLOG_UART_ENABLED
    if (s_uart_fd < 0) {
        return;
    }
    for (size_t i = 0; i < CONSOLE_READ_BUDGET; ++i) {
        char byte;
        if (read(s_uart_fd, &byte, 1) != 1) {
            break;
        }
        if (receive_byte(&s_uart_line, byte)) {
            if (!s_uart_line.discard && strcmp(s_uart_line.text, "resetlog") == 0) {
                putchar('\n');
                esp_bms_reset_log_print();
                fflush(stdout);
            }
            s_uart_line.length = 0;
            s_uart_line.discard = false;
            break;
        }
    }
#endif
}

void esp_bms_usb_console_poll(const esp_bms_idf_runtime_t *runtime,
                             esp_bms_lvgl_action_event_t *event)
{
#if CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG_ENABLED
    if (!s_usb_ready) {
        return;
    }
    for (size_t i = 0; i < CONSOLE_READ_BUDGET; ++i) {
        char byte;
        if (usb_serial_jtag_read_bytes(&byte, 1, 0) != 1) {
            break;
        }
        if (receive_byte(&s_usb_line, byte)) {
            putchar('\n');
            if (s_usb_line.discard) {
                puts("BMSUSB ERROR invalid_line");
            } else {
                run_command(s_usb_line.text, runtime, event);
            }
            s_usb_line.length = 0;
            s_usb_line.discard = false;
            fflush(stdout);
            break;
        }
    }
#else
    (void)runtime;
    (void)event;
#endif
}

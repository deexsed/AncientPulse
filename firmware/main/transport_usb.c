#include "transport.h"

#include <stdio.h>
#include <string.h>

#include "driver/usb_serial_jtag.h"
#include "esp_check.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"

static char body[GSI_MAX_BODY + 1];

static const char *control(size_t length, char reply[400])
{
    body[length] = 0;
    if (strcmp(body, "@claim") == 0) {
        const device_settings_t settings = device_settings_get();
        snprintf(reply, 400, "TOKEN %s\n", settings.token);
        return reply;
    }
    bool write = strncmp(body, "@set ", 5) == 0;
    if (!write && strncmp(body, "@get ", 5) != 0) {
        return "ERR 400\n";
    }
    char *argument = strchr(body + 5, ' ');
    if (argument) {
        *argument++ = 0;
    }
    if (!device_settings_authorized(body + 5)) {
        return "ERR 403\n";
    }
    if (write) {
        bool restart = false;
        esp_err_t error = argument ? device_settings_apply(argument, strlen(argument), &restart) :
            ESP_ERR_INVALID_ARG;
        if (error != ESP_OK) {
            return error == ESP_ERR_INVALID_ARG ? "ERR 400\n" : "ERR 500\n";
        }
        if (restart) {
            device_restart_soon();
        }
        return "SET OK\n";
    }
    int size = device_settings_json(reply + 4, 394);
    if (size < 0) {
        return "ERR 500\n";
    }
    memcpy(reply, "SET ", 4);
    strcpy(reply + 4 + size, "\n");
    return reply;
}

static void usb_receive(void *ctx)
{
    char chunk[256];
    size_t used = 0;
    bool oversized = false;
    while (true) {
        int count = usb_serial_jtag_read_bytes(chunk, sizeof(chunk), pdMS_TO_TICKS(250));
        for (int i = 0; i < count; ++i) {
            char byte = chunk[i];
            if (byte == '\r') {
                // The bridge aborts any incomplete frame after reopening the port.
                used = 0;
                oversized = false;
                continue;
            }
            if (byte != '\n') {
                if (used < GSI_MAX_BODY) {
                    body[used++] = byte;
                } else {
                    oversized = true;
                }
                continue;
            }
            if (used) {
                const char *reply = "GSI 413\n";
                char control_reply[400];
                if (!oversized && used == 3 && memcmp(body, "@ip", 3) == 0) {
                    char address[16] = "";
#ifdef CONFIG_TRACKER_HAS_WIFI
                    transport_wifi_address(address);
#endif
                    snprintf(control_reply, sizeof(control_reply), "IP %s\n", address);
                    reply = control_reply;
                } else if (!oversized && body[0] == '@') {
                    reply = control(used, control_reply);
                } else if (!oversized) {
                    switch (transport_publish(body, used, GSI_SOURCE_USB)) {
                    case GSI_OK:        reply = "GSI 200\n"; break;
                    case GSI_BAD_JSON:  reply = "GSI 400\n"; break;
                    case GSI_FORBIDDEN: reply = "GSI 403\n"; break;
                    }
                }
                usb_serial_jtag_write_bytes(reply, strlen(reply), pdMS_TO_TICKS(200));
            }
            used = 0;
            oversized = false;
        }
    }
}

bool transport_usb_connected(void)
{
    return usb_serial_jtag_is_connected();
}

esp_err_t transport_usb_start(void)
{
    usb_serial_jtag_driver_config_t config = {.rx_buffer_size = 2048, .tx_buffer_size = 256};
    ESP_RETURN_ON_ERROR(usb_serial_jtag_driver_install(&config), "usb", "install serial driver");
    if (xTaskCreate(usb_receive, "gsi_usb", 6144, NULL, 5, NULL) != pdPASS) {
        usb_serial_jtag_driver_uninstall();
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}


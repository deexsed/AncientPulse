#include "transport.h"

#include <stdio.h>
#include <string.h>

#include "driver/usb_serial_jtag.h"
#include "esp_check.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"

static char body[GSI_MAX_BODY + 1];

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
                char ip_reply[20];
                if (!oversized && used == 3 && memcmp(body, "@ip", 3) == 0) {
                    char address[16] = "";
#ifdef CONFIG_TRACKER_HAS_WIFI
                    transport_wifi_address(address);
#endif
                    snprintf(ip_reply, sizeof(ip_reply), "IP %s\n", address);
                    reply = ip_reply;
                } else if (!oversized) {
                    switch (transport_publish(body, used)) {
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


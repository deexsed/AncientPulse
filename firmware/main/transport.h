#pragma once

#include "esp_err.h"
#include "gsi.h"
#include "device_settings.h"

esp_err_t transport_usb_start(void);
bool transport_usb_connected(void);
esp_err_t transport_wifi_start(void);
void transport_wifi_poll(int64_t now);
bool transport_wifi_address(char address[16]);
bool transport_wifi_setup(char ssid[20], char key[13]);
bool transport_wifi_setup_address(char address[16]);

// The receive task provides one spare byte for the terminating NUL.
gsi_result_t transport_publish(char *body, size_t length, gsi_source_t source);

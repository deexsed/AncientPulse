#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

typedef struct {
    uint32_t version, notice_mask;
    uint16_t idle_seconds;
    uint8_t hp_low;
    char ssid[33], password[64], token[65];
} device_settings_t;

typedef enum { GSI_SOURCE_NONE, GSI_SOURCE_USB, GSI_SOURCE_WIFI } gsi_source_t;

typedef struct {
    gsi_source_t source;
    int64_t last_packet_us;
} device_activity_t;

esp_err_t device_settings_init(void);
device_settings_t device_settings_get(void);
bool device_settings_authorized(const char *token);
int device_settings_json(char *out, size_t capacity);
esp_err_t device_settings_apply(const char *json, size_t length, bool *restart);
void device_restart_soon(void);
void device_activity_record(gsi_source_t source, int64_t now);
device_activity_t device_activity_get(void);

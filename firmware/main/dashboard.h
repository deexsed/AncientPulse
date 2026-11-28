#pragma once

#include "esp_err.h"
#include "match_view.h"
#include "device_settings.h"

typedef enum {
    SCREEN_BOOT,
    SCREEN_SETUP,
    SCREEN_WIFI,
    SCREEN_WAITING,
    SCREEN_LAST_FRAME,
    SCREEN_STALE,
    SCREEN_MATCH,
    SCREEN_BLANK,
} screen_t;

typedef struct {
    char ip[16], ap_name[20], ap_key[13], ap_ip[16];
    int packet_age;
    gsi_source_t source;
    bool usb, wifi_available, wifi_configured;
} dashboard_link_t;

esp_err_t dashboard_draw(screen_t screen, const dashboard_link_t *link, const match_t *match,
    const match_signals_t *signals);

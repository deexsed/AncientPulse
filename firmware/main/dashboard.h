#pragma once

#include "esp_err.h"
#include "match_view.h"

typedef enum {
    SCREEN_SETUP,
    SCREEN_WIFI,
    SCREEN_WAITING,
    SCREEN_STALE,
    SCREEN_MATCH,
    SCREEN_BLANK,
} screen_t;

esp_err_t dashboard_draw(screen_t screen, const char *ip, const match_t *match,
    const match_signals_t *signals);

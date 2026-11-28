#pragma once

#include "esp_err.h"
#include "gsi.h"

typedef enum {
    SCREEN_SETUP,
    SCREEN_WIFI,
    SCREEN_WAITING,
    SCREEN_STALE,
    SCREEN_MATCH,
} screen_t;

esp_err_t dashboard_draw(screen_t screen, const char *ip, const match_t *match);

#pragma once

#include "gsi.h"
#include "match_notice.h"

enum { FARM_MINUTES = 5 };

typedef struct {
    int last_hits;
    int gpm;
} farm_minute_t;

typedef struct {
    farm_minute_t farm[FARM_MINUTES];
    match_notice_t notice;
    int best_last_hits, best_minute, peak_gpm;
    int item_clock[GSI_ITEM_SLOTS - 1];
    uint8_t ability_glow[GSI_ABILITY_SLOTS], item_glow[GSI_ITEM_SLOTS];
    uint8_t hp_glow;
    bool animating;
} match_signals_t;

typedef struct {
    match_t last;
    farm_minute_t farm[FARM_MINUTES];  // Oldest to newest, including the current minute.
    int minute, last_hits;
    int best_last_hits, best_minute, peak_gpm;
    int item_clock[GSI_OWNED_SLOTS];
    bool inventory_gap;
    int64_t last_at, finished_at;
    int64_t ability_ready_at[GSI_ABILITY_SLOTS], item_ready_at[GSI_ITEM_SLOTS];
    match_notices_t notices;
} match_view_t;

void match_view_init(match_view_t *view);
void match_view_notice_policy(match_view_t *view, uint8_t hp, uint32_t enabled);
void match_view_accept(match_view_t *view, const match_t *match, int64_t received_at);
void match_view_tick(match_view_t *view, int64_t now);
bool match_view_summary_active(const match_view_t *view, int64_t now);
match_signals_t match_view_signals(const match_view_t *view, int64_t now);
bool match_item_is_blink(uint32_t id);

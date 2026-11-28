#pragma once

#include "gsi.h"
#include "match_notice.h"
#include "objectives.h"

enum { FARM_MINUTES = 5 };

typedef enum {
    KEY_UNKNOWN, KEY_ABSENT, KEY_UNLEARNED, KEY_EMPTY, KEY_COOLDOWN, KEY_BLOCKED, KEY_READY, KEY_BAG, KEY_STASH,
} key_state_t;

typedef struct {
    key_state_t state;
    int seconds;
} key_action_t;

enum { KEY_ULT, KEY_BKB, KEY_BLINK, KEY_TP, KEY_ACTION_COUNT };

typedef enum { MATCH_FEED_FRESH, MATCH_FEED_STALE, MATCH_FEED_LOST } match_feed_t;

typedef struct {
    int last_hits;
    int gpm;
} farm_minute_t;

typedef struct {
    uint64_t match_id;
    int32_t gpm, lh_at_10;
} match_record_t;

typedef struct {
    int gpm, lh_at_10;
} match_delta_t;

typedef struct {
    match_record_t last;
    int32_t best_gpm, best_lh_at_10;
} hero_history_t;

enum { RECORD_GPM = 1, RECORD_LH_AT_10 = 2 };

typedef struct {
    int cooldown_span;
    int64_t leveled_at;
} action_visual_t;

typedef struct {
    farm_minute_t farm[FARM_MINUTES];
    match_notice_t notice;
    fight_delta_t fight;
    uint8_t skill_locks, item_locks;
    bool teleport_lock;
    int best_last_hits, best_minute, peak_gpm;
    int farm_last_minute;
    int item_clock[GSI_ITEM_SLOTS - 1];
    uint8_t ability_glow[GSI_ABILITY_SLOTS], item_glow[GSI_ITEM_SLOTS];
    uint8_t hp_glow, teleport_glow;
    uint8_t hp_trail_opacity;
    int hp_trail_from, hp_lost;
    int live_lh_delta;
    bool live_lh_hint;
    uint8_t skill_levels[GSI_ABILITY_SLOTS], skill_progress[GSI_ABILITY_SLOTS];
    uint8_t item_progress[GSI_ITEM_SLOTS], teleport_progress;
    uint32_t fight_ready_icons[3];
    team_t lead_flash;
    uint8_t records;
    bool low_hp;
    bool buyback_ready_hint, teleport_empty_hint, respawn_hint;
    match_delta_t comparison;
    objective_view_t objectives;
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
    int64_t teleport_ready_at;
    int64_t buyback_hint_at, teleport_hint_at;
    int64_t hp_lost_at, respawn_hint_at;
    int hp_trail_from, lh_at_10;
    int64_t lh_at_10_at, lead_at;
    action_visual_t skill_visual[GSI_ABILITY_SLOTS], item_visual[GSI_ITEM_SLOTS], teleport_visual;
    uint32_t fight_ready_icons[3];
    int64_t fight_ready_at[3];
    team_t last_leader;
    uint8_t records;
    match_delta_t comparison;
    match_notices_t notices;
    objective_history_t objective_history;
    uint8_t skill_locks, item_locks;
    bool teleport_lock;
} match_view_t;

void match_view_init(match_view_t *view);
void match_view_notice_policy(match_view_t *view, uint8_t hp, uint32_t enabled);
void match_view_accept(match_view_t *view, const match_t *match, int64_t received_at);
void match_view_hold_pause(const match_view_t *view, match_t *match, int64_t now);
void match_view_tick(match_view_t *view, int64_t now);
bool match_view_summary_active(const match_view_t *view, int64_t now);
const match_t *match_view_last_summary(const match_view_t *view);
match_signals_t match_view_signals(const match_view_t *view, int64_t now);
bool match_item_is_blink(uint32_t id);
key_action_t match_teleport_state(const match_t *match);
void match_key_actions(const match_t *match, key_action_t actions[KEY_ACTION_COUNT]);
match_feed_t match_feed_state(int64_t age_us);
bool match_view_record(const match_view_t *view, match_record_t *record);
match_delta_t match_record_compare(const match_record_t *current, const match_record_t *previous);
uint8_t match_history_update(hero_history_t *history, match_record_t record);
void match_view_live_comparison(const match_view_t *view, const hero_history_t *history,
    int64_t now, match_signals_t *signals);

#pragma once

#include "gsi.h"

typedef enum {
    NOTICE_NONE,
    NOTICE_ITEM,
    NOTICE_ASSIST,
    NOTICE_LEVEL,
    NOTICE_KILL,
    NOTICE_DEATH,
    NOTICE_LOW_HP,
} notice_kind_t;

typedef struct {
    uint32_t icon;
    int clock;
} notice_item_t;

typedef struct {
    notice_kind_t kind;
    int value;
    notice_item_t items[2];
} match_notice_t;

typedef struct {
    match_notice_t notice;
    int64_t raised_at;
} notice_entry_t;

enum { MATCH_NOTICE_CAPACITY = 6 };

typedef struct { int kills, deaths, assists; } fight_delta_t;

typedef struct {
    notice_entry_t queue[MATCH_NOTICE_CAPACITY], active;
    int count;
    int64_t active_until, low_hp_at;
    int64_t fight_started, fight_until;
    fight_delta_t fight;
    bool low_hp_latched;
    uint8_t hp_threshold;
    uint32_t enabled;
} match_notices_t;

void match_notices_accept(match_notices_t *state, const match_t *previous,
    const match_t *current, bool continuous, bool group_combat, const int *previous_slots, int64_t now);
void match_notices_tick(match_notices_t *state, int64_t now);

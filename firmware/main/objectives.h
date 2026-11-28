#pragma once

#include "gsi.h"

typedef struct {
    // Timestamps are game_time + 1, leaving zero for an unseen event.
    int roshan[3], aegis_pickup, aegis_end, tormentor;
    bool from_start;
} objective_history_t;

typedef enum {
    TIMER_NONE, TIMER_COUNTDOWN, TIMER_MAXIMUM, TIMER_RANGE, TIMER_WINDOW, TIMER_CHECK, TIMER_ALIVE,
} objective_timer_kind_t;

typedef struct {
    objective_timer_kind_t kind;
    int seconds, upper_seconds;
} objective_timer_t;

typedef struct {
    objective_timer_t roshan, aegis, tormentor, river, bounty, lotus;
    bool water, show;
} objective_view_t;

void objectives_accept(objective_history_t *history, const match_t *match, bool interrupted);
objective_view_t objectives_view(const objective_history_t *history, const match_t *match);

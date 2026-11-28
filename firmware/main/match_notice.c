#include "match_notice.h"

#include <string.h>

static const int64_t NOTICE_US = INT64_C(1750000);
static const int64_t NOTICE_TTL_US = INT64_C(6500000);

static void append_item(match_notice_t *notice, notice_item_t item)
{
    notice->items[1] = notice->items[0];
    notice->items[0] = item;
}

static void merge(match_notice_t *pending, const match_notice_t *entry)
{
    if (entry->kind == NOTICE_LEVEL) {
        pending->value = entry->value;
    } else {
        const int64_t total = (int64_t)pending->value + entry->value;
        pending->value = (int)(total > 999999 ? 999999 : total);
        if (entry->kind == NOTICE_ITEM) {
            if (entry->items[1].icon) append_item(pending, entry->items[1]);
            if (entry->items[0].icon) append_item(pending, entry->items[0]);
        }
    }
}

static void enqueue(match_notices_t *state, notice_entry_t entry)
{
    match_notice_t *notice = &entry.notice;
    if (!(state->enabled & (UINT32_C(1) << notice->kind))) {
        return;
    }
    if (state->active.notice.kind == notice->kind && entry.raised_at < state->active_until) {
        merge(&state->active.notice, notice);
        return;
    }
    for (int i = 0; i < state->count; ++i) {
        notice_entry_t *pending = &state->queue[i];
        if (pending->notice.kind == notice->kind) {
            if (entry.raised_at - pending->raised_at >= NOTICE_TTL_US) {
                *pending = entry;
            } else {
                merge(&pending->notice, notice);
                pending->raised_at = entry.raised_at;
            }
            return;
        }
    }
    int index = 0;
    while (index < state->count && state->queue[index].notice.kind >= notice->kind) {
        ++index;
    }
    if (index == MATCH_NOTICE_CAPACITY) {
        return;
    }
    if (state->count < MATCH_NOTICE_CAPACITY) {
        ++state->count;
    }
    memmove(state->queue + index + 1, state->queue + index,
        (state->count - index - 1) * sizeof(entry));
    state->queue[index] = entry;
}

void match_notices_tick(match_notices_t *state, int64_t now)
{
    if (state->active.notice.kind != NOTICE_NONE && now < state->active_until) {
        return;
    }
    state->active = (notice_entry_t){0};
    while (state->count > 0) {
        notice_entry_t candidate = state->queue[0];
        --state->count;
        memmove(state->queue, state->queue + 1, state->count * sizeof(candidate));
        if (now - candidate.raised_at <= NOTICE_TTL_US) {
            state->active = candidate;
            state->active_until = now + NOTICE_US;
            return;
        }
    }
}

static void low_hp(match_notices_t *state, const match_t *match, bool continuous, int64_t now)
{
    if (match->alive != 1 || !(state->enabled & (UINT32_C(1) << NOTICE_LOW_HP))) {
        state->low_hp_latched = false;
        state->low_hp_at = 0;
        return;
    }
    if (match->max_health <= 0 || match->health < 0) {
        return;
    }
    int hp = match->health < match->max_health ? match->health : match->max_health;
    bool low = (int64_t)hp * 100 < (int64_t)match->max_health * state->hp_threshold;
    bool recovered = (int64_t)hp * 100 > (int64_t)match->max_health * (state->hp_threshold + 10);
    if (recovered) {
        state->low_hp_at = 0;
    }
    if (!continuous || recovered) {
        state->low_hp_latched = low;
    }
    if (continuous && low && !state->low_hp_latched) {
        state->low_hp_latched = true;
        state->low_hp_at = now;
    }
}

static void new_items(match_notices_t *state, const match_t *current,
    const int *previous_slots, int64_t now)
{
    if (!previous_slots) {
        return;
    }
    notice_entry_t entry = {.notice.kind = NOTICE_ITEM, .raised_at = now};
    for (int i = 0; i < GSI_OWNED_SLOTS; ++i) {
        uint32_t id = current->inventory[i];
        if (id && previous_slots[i] < 0) {
            ++entry.notice.value;
            append_item(&entry.notice, (notice_item_t){id, current->clock});
        }
    }
    if (entry.notice.value > 0) {
        enqueue(state, entry);
    }
}

static void positive_delta(match_notices_t *state, notice_kind_t kind, int before, int after,
    int64_t now)
{
    if (before >= 0 && after > before) {
        int value = kind == NOTICE_LEVEL ? after : after - before;
        enqueue(state, (notice_entry_t){.notice = {.kind = kind, .value = value}, .raised_at = now});
    }
}

void match_notices_accept(match_notices_t *state, const match_t *previous,
    const match_t *current, bool continuous, const int *previous_slots, int64_t now)
{
    if (!continuous) {
        *state = (match_notices_t){.enabled = state->enabled, .hp_threshold = state->hp_threshold};
        low_hp(state, current, false, now);
        return;
    }
    low_hp(state, current, previous->alive == 1 && previous->max_health > 0 && previous->health >= 0, now);
    positive_delta(state, NOTICE_LEVEL, previous->level, current->level, now);
    positive_delta(state, NOTICE_KILL, previous->kills, current->kills, now);
    positive_delta(state, NOTICE_DEATH, previous->deaths, current->deaths, now);
    positive_delta(state, NOTICE_ASSIST, previous->assists, current->assists, now);
    new_items(state, current, previous_slots, now);
    // A death can interrupt a routine banner. HP and ready pulses are drawn independently.
    if (state->count && state->queue[0].notice.kind == NOTICE_DEATH &&
        state->active.notice.kind != NOTICE_DEATH && state->active_until > now) {
        state->active_until = now;
    }
}

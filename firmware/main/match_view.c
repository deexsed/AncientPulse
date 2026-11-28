#include "match_view.h"

#include <string.h>
#include "icons.h"

static const int64_t SUMMARY_US = INT64_C(12000000);
static const int64_t PULSE_US = INT64_C(480000);
static const int64_t CONTINUITY_US = INT64_C(8000000);
static const int64_t HINT_US = INT64_C(4000000);
static const int64_t HP_TRAIL_US = INT64_C(1200000);
static const int64_t RESPAWN_HINT_US = INT64_C(2400000);
static const int64_t LEVEL_HINT_US = INT64_C(1150000);
static const int64_t LEAD_HINT_US = INT64_C(1400000);
static const farm_minute_t missing = {GSI_UNKNOWN, GSI_UNKNOWN};

void match_view_init(match_view_t *view)
{
    *view = (match_view_t){.minute = -1, .last_hits = GSI_UNKNOWN,
        .best_last_hits = GSI_UNKNOWN, .best_minute = -1, .peak_gpm = GSI_UNKNOWN,
        .lh_at_10 = GSI_UNKNOWN, .comparison = {GSI_UNKNOWN, GSI_UNKNOWN},
        .notices = {.hp_threshold = 25, .enabled = 126}};
    for (int i = 0; i < FARM_MINUTES; ++i) {
        view->farm[i] = missing;
    }
    for (int i = 0; i < GSI_OWNED_SLOTS; ++i) {
        view->item_clock[i] = GSI_UNKNOWN;
    }
}

void match_view_notice_policy(match_view_t *view, uint8_t hp, uint32_t enabled)
{
    if (view->notices.hp_threshold != hp || view->notices.enabled != enabled) {
        view->notices = (match_notices_t){.hp_threshold = hp, .enabled = enabled};
    }
}

static void accept_farm(match_view_t *view, const match_t *match)
{
    if (match->clock < 0) {
        return;
    }
    int minute = match->clock / 60;
    if (minute < view->minute) {
        return;
    }
    int jump = view->minute < 0 ? FARM_MINUTES : minute - view->minute;
    if (jump > 0) {
        int shift = jump < FARM_MINUTES ? jump : FARM_MINUTES;
        memmove(view->farm, view->farm + shift, (FARM_MINUTES - shift) * sizeof(*view->farm));
        for (int i = FARM_MINUTES - shift; i < FARM_MINUTES; ++i) {
            view->farm[i] = missing;
        }
        view->minute = minute;
    }

    farm_minute_t *current = &view->farm[FARM_MINUTES - 1];
    if (match->last_hits != GSI_UNKNOWN) {
        if (view->last_hits != GSI_UNKNOWN && jump <= 1 && match->last_hits >= view->last_hits) {
            if (current->last_hits == GSI_UNKNOWN) {
                current->last_hits = 0;
            }
            current->last_hits += match->last_hits - view->last_hits;
        }
        view->last_hits = match->last_hits;
    } else if (jump > 0) {
        view->last_hits = GSI_UNKNOWN;
    }
    if (match->gpm != GSI_UNKNOWN) {
        current->gpm = match->gpm;
    }
    if (current->last_hits > view->best_last_hits) {
        view->best_last_hits = current->last_hits;
        view->best_minute = minute;
    }
}

bool match_item_is_blink(uint32_t id)
{
    return id == icon_id("item_blink") || id == icon_id("item_arcane_blink") ||
        id == icon_id("item_overwhelming_blink") || id == icon_id("item_swift_blink");
}

match_feed_t match_feed_state(int64_t age_us)
{
    if (age_us >= CONTINUITY_US) {
        return MATCH_FEED_LOST;
    }
    return age_us >= INT64_C(3000000) ? MATCH_FEED_STALE : MATCH_FEED_FRESH;
}

static key_action_t key_state(const action_t *action, bool ability)
{
    if (ability && action->level == 0) return (key_action_t){KEY_UNLEARNED, 0};
    if (action->cooldown > 0) return (key_action_t){KEY_COOLDOWN, action->cooldown};
    if (action->can_cast == 0) return (key_action_t){KEY_BLOCKED, 0};
    if (action->cooldown == 0 && action->can_cast == 1) return (key_action_t){KEY_READY, 0};
    return (key_action_t){KEY_UNKNOWN, 0};
}

key_action_t match_teleport_state(const match_t *match)
{
    const action_t *tp = &match->teleport;
    if (tp->name[0]) {
        return tp->charges == 0 ? (key_action_t){KEY_EMPTY, 0} : key_state(tp, false);
    }
    bool observed = (match->inventory_mask & (UINT32_C(1) << GSI_TELEPORT_SLOT)) != 0;
    return (key_action_t){observed ? KEY_EMPTY : KEY_UNKNOWN, 0};
}

static void prefer_action(key_action_t *selected, key_action_t candidate)
{
    if (selected->state == KEY_ABSENT || candidate.state == KEY_READY ||
        (candidate.state == KEY_COOLDOWN && selected->state != KEY_READY &&
         (selected->state != KEY_COOLDOWN || candidate.seconds < selected->seconds))) {
        *selected = candidate;
    }
}

void match_key_actions(const match_t *match, key_action_t actions[KEY_ACTION_COUNT])
{
    actions[KEY_ULT] = (key_action_t){KEY_ABSENT, 0};
    actions[KEY_BKB] = (key_action_t){KEY_ABSENT, 0};
    actions[KEY_BLINK] = (key_action_t){KEY_ABSENT, 0};
    actions[KEY_TP] = match_teleport_state(match);
    for (int i = 0; i < GSI_ABILITY_SLOTS; ++i) {
        const action_t *ability = &match->abilities[i];
        if (ability->ultimate && !ability->passive) {
            prefer_action(&actions[KEY_ULT], key_state(ability, true));
        }
    }
    for (int i = 0; i < GSI_ITEM_SLOTS - 1; ++i) {
        const action_t *item = &match->items[i];
        if (item->icon == icon_id("item_black_king_bar")) {
            prefer_action(&actions[KEY_BKB], key_state(item, false));
        } else if (match_item_is_blink(item->icon)) {
            prefer_action(&actions[KEY_BLINK], key_state(item, false));
        }
    }
    for (int i = GSI_BACKPACK_FIRST; i < GSI_NEUTRAL_SLOT; ++i) {
        if (!(match->inventory_mask & (UINT32_C(1) << i))) continue;
        uint32_t item = match->inventory[i];
        int key = item == icon_id("item_black_king_bar") ? KEY_BKB :
            match_item_is_blink(item) ? KEY_BLINK : -1;
        if (key >= 0 && actions[key].state == KEY_ABSENT) {
            actions[key].state = i < GSI_STASH_FIRST ? KEY_BAG : KEY_STASH;
        }
    }
}

static void accept_ready(int64_t *started, const action_t *old, const action_t *current,
    bool watched, int64_t now)
{
    if (!watched || !current->icon || old->icon != current->icon ||
        current->can_cast != 1 || current->cooldown != 0 || current->level == 0) {
        *started = 0;
    } else if (old->cooldown > 0) {
        *started = now;
    }
}

static bool buyback_known(const match_t *match)
{
    return match->buyback_cost > 0 && match->gold >= 0 && match->buyback_cooldown >= 0;
}

static bool buyback_ready(const match_t *match)
{
    return buyback_known(match) && match->gold >= match->buyback_cost && match->buyback_cooldown == 0;
}

static void accept_hints(match_view_t *view, const match_t *match, int64_t now, bool continuous)
{
    const match_t *previous = &view->last;
    if (!continuous || previous->paused || match->paused ||
        match_feed_state(now - view->last_at) != MATCH_FEED_FRESH) {
        view->buyback_hint_at = 0;
        view->teleport_hint_at = 0;
        view->hp_lost_at = 0;
        view->respawn_hint_at = 0;
        return;
    }
    if (!buyback_ready(match)) {
        view->buyback_hint_at = 0;
    } else if (buyback_known(previous) && !buyback_ready(previous)) {
        view->buyback_hint_at = now;
    }
    if (match_teleport_state(match).state != KEY_EMPTY) {
        view->teleport_hint_at = 0;
    } else if (previous->teleport.name[0] && previous->teleport.charges > 0) {
        view->teleport_hint_at = now;
    }
    if (match->alive != 1) {
        view->respawn_hint_at = 0;
    } else if (previous->alive == 0) {
        view->respawn_hint_at = now;
    }
    if (match->alive != 1 || previous->alive != 1 || match->max_health <= 0 ||
        match->max_health != previous->max_health || match->health < 0 ||
        previous->health < match->health) {
        view->hp_lost_at = 0;
    } else if (match->health < previous->health) {
        bool trailing = view->hp_lost_at && now - view->hp_lost_at < HP_TRAIL_US;
        int before = trailing ? view->hp_trail_from : previous->health;
        if ((int64_t)(before - match->health) * 100 >= (int64_t)match->max_health * 10) {
            view->hp_trail_from = before;
            view->hp_lost_at = now;
            view->respawn_hint_at = 0;
        }
    }
}

static match_t complete_match(const match_t *sample, const match_t *previous)
{
    match_t result = *sample;
    if (!result.hero[0]) {
        memcpy(result.hero, previous->hero, sizeof(result.hero));
        result.hero_icon = previous->hero_icon;
    }
    if (result.team == TEAM_UNKNOWN) {
        result.team = previous->team;
    }
    if (result.winner == TEAM_UNKNOWN) {
        result.winner = previous->winner;
    }
    if (result.clock == GSI_UNKNOWN) {
        result.clock = previous->clock;
    }
    if (result.radiant_score == GSI_UNKNOWN) {
        result.radiant_score = previous->radiant_score;
    }
    if (result.dire_score == GSI_UNKNOWN) {
        result.dire_score = previous->dire_score;
    }
    if (result.team_score == GSI_UNKNOWN) {
        result.team_score = previous->team_score;
    }
    if (result.kills == GSI_UNKNOWN) {
        result.kills = previous->kills;
    }
    if (result.deaths == GSI_UNKNOWN) {
        result.deaths = previous->deaths;
    }
    if (result.assists == GSI_UNKNOWN) {
        result.assists = previous->assists;
    }
    if (result.net_worth == GSI_UNKNOWN) {
        result.net_worth = previous->net_worth;
        result.net_worth_estimated = previous->net_worth_estimated;
    }
    if (result.gpm == GSI_UNKNOWN) {
        result.gpm = previous->gpm;
    }
    return result;
}

static bool new_match(const match_t *previous, const match_t *current)
{
    if (previous->match_id && current->match_id) {
        return previous->match_id != current->match_id;
    }
    return current->phase == MATCH_DRAFT ||
        (current->phase != MATCH_FINISHED &&
         (previous->phase == MATCH_FINISHED ||
          (previous->phase == MATCH_LIVE && current->phase == MATCH_PRE_GAME) ||
          (previous->hero_icon && current->hero_icon && previous->hero_icon != current->hero_icon) ||
          (current->clock != GSI_UNKNOWN && previous->clock != GSI_UNKNOWN &&
           current->clock < previous->clock - 10)));
}

static void hold_action(const action_t *old, action_t *current)
{
    if (old->icon && current->icon == old->icon && old->cooldown >= 0) current->cooldown = old->cooldown;
}

void match_view_hold_pause(const match_view_t *view, match_t *match, int64_t now)
{
    const match_t *old = &view->last;
    if (!match->paused || old->phase != match->phase || !view->last_at ||
        match_feed_state(now - view->last_at) != MATCH_FEED_FRESH || new_match(old, match) ||
        !((old->match_id && old->match_id == match->match_id) ||
          (old->hero_icon && old->hero_icon == match->hero_icon))) return;
    if (old->clock != GSI_UNKNOWN) match->clock = old->clock;
    if (old->objectives.game_time >= 0) match->objectives.game_time = old->objectives.game_time;
    if (old->buyback_cooldown >= 0) match->buyback_cooldown = old->buyback_cooldown;
    if (old->alive == 0 && match->alive == 0 && old->respawn >= 0) match->respawn = old->respawn;
    for (int i = 0; i < GSI_ABILITY_SLOTS; ++i) hold_action(&old->abilities[i], &match->abilities[i]);
    for (int i = 0; i < GSI_ITEM_SLOTS; ++i) hold_action(&old->items[i], &match->items[i]);
    hold_action(&old->teleport, &match->teleport);
}

static bool locked(const action_t *old, const action_t *current)
{
    return current->icon && current->icon == old->icon && !current->passive &&
        current->level != 0 && old->level != 0 && old->cooldown == 0 && current->cooldown == 0 &&
        old->can_cast == 0 && current->can_cast == 0;
}

static void accept_locks(match_view_t *view, const match_t *match, int64_t now, bool continuous)
{
    view->skill_locks = 0;
    view->item_locks = 0;
    view->teleport_lock = false;
    if (!continuous || match->paused || view->last.paused || match->alive != 1 || view->last.alive != 1 ||
        match_feed_state(now - view->last_at) != MATCH_FEED_FRESH) return;
    for (int i = 0; i < GSI_ABILITY_SLOTS; ++i) {
        if (locked(&view->last.abilities[i], &match->abilities[i])) view->skill_locks |= (uint8_t)(1u << i);
    }
    for (int i = 0; i < GSI_ITEM_SLOTS; ++i) {
        if (locked(&view->last.items[i], &match->items[i])) view->item_locks |= (uint8_t)(1u << i);
    }
    view->teleport_lock = match->teleport.charges != 0 && view->last.teleport.charges != 0 &&
        locked(&view->last.teleport, &match->teleport);
}

static void accept_action_visual(action_visual_t *visual, const action_t *old,
    const action_t *current, bool fresh, bool paused, int64_t now)
{
    if (!fresh || !current->icon || current->icon != old->icon) {
        *visual = (action_visual_t){0};
        return;
    }
    if (!paused && old->level >= 0 && current->level > old->level) visual->leveled_at = now;
    if (!paused && old->cooldown == 0 && current->cooldown > 0) {
        visual->cooldown_span = current->cooldown;
    } else if (current->cooldown <= 0 || current->cooldown > visual->cooldown_span) {
        visual->cooldown_span = 0;
    }
}

static int team_score(const match_t *match, team_t team)
{
    const int score = team == TEAM_RADIANT ? match->radiant_score : match->dire_score;
    return score == GSI_UNKNOWN && match->team == team ? match->team_score : score;
}

static void accept_visuals(match_view_t *view, const match_t *match, int64_t now, bool fresh)
{
    const match_t *old = &view->last;
    const bool paused = match->paused || old->paused;
    for (int i = 0; i < GSI_ABILITY_SLOTS; ++i) {
        accept_action_visual(&view->skill_visual[i], &old->abilities[i], &match->abilities[i], fresh, paused, now);
    }
    for (int i = 0; i < GSI_ITEM_SLOTS; ++i) {
        accept_action_visual(&view->item_visual[i], &old->items[i], &match->items[i], fresh, paused, now);
    }
    accept_action_visual(&view->teleport_visual, &old->teleport, &match->teleport, fresh, paused, now);
    const int radiant = team_score(match, TEAM_RADIANT), dire = team_score(match, TEAM_DIRE);
    if (!fresh || paused || radiant < 0 || dire < 0) {
        view->lead_at = 0;
        view->last_leader = TEAM_UNKNOWN;
    }
    if (radiant >= 0 && dire >= 0 && radiant != dire && !paused && match->phase == MATCH_LIVE) {
        const team_t leader = radiant > dire ? TEAM_RADIANT : TEAM_DIRE;
        if (fresh && view->last_leader != TEAM_UNKNOWN && leader != view->last_leader) view->lead_at = now;
        view->last_leader = leader;
    } else if (radiant == dire) {
        view->lead_at = 0;
    }
}

static void remember_fight_ready(match_view_t *view, int key, uint32_t icon, int64_t now)
{
    if (now < view->notices.fight_until) {
        view->fight_ready_icons[key] = icon;
        view->fight_ready_at[key] = now;
    }
}

static bool track_items(match_view_t *view, const match_t *match, bool recent,
    int prior_slots[GSI_OWNED_SLOTS])
{
    if (!match->inventory_mask) {
        view->inventory_gap = true;
        return false;
    }
    bool comparable = recent && !view->inventory_gap &&
        match->inventory_mask == view->last.inventory_mask;
    view->inventory_gap = false;
    uint32_t used = 0;
    for (int i = 0; i < GSI_OWNED_SLOTS; ++i) {
        uint32_t id = match->inventory[i];
        prior_slots[i] = -1;
        if (id && id == view->last.inventory[i]) {
            prior_slots[i] = i;
            used |= UINT32_C(1) << i;
        }
    }
    int next_clock[GSI_OWNED_SLOTS];
    for (int i = 0; i < GSI_OWNED_SLOTS; ++i) {
        uint32_t id = match->inventory[i];
        int prior = prior_slots[i];
        if (id && prior < 0) {
            for (int old = 0; old < GSI_OWNED_SLOTS; ++old) {
                if (!(used & (UINT32_C(1) << old)) && view->last.inventory[old] == id) {
                    prior = old;
                    used |= UINT32_C(1) << old;
                    break;
                }
            }
        }
        prior_slots[i] = prior;
        next_clock[i] = prior >= 0 ? view->item_clock[prior] :
            id && comparable ? match->clock : GSI_UNKNOWN;
    }
    memcpy(view->item_clock, next_clock, sizeof(next_clock));
    return comparable;
}

void match_view_accept(match_view_t *view, const match_t *match, int64_t received_at)
{
    if (match->phase == MATCH_IDLE || match->phase == MATCH_SPECTATOR) {
        // Do not infer a ready transition across a lobby or spectatorship.
        view->last_at = 0;
        memset(view->ability_ready_at, 0, sizeof(view->ability_ready_at));
        memset(view->item_ready_at, 0, sizeof(view->item_ready_at));
        view->teleport_ready_at = 0;
        view->buyback_hint_at = 0;
        view->teleport_hint_at = 0;
        view->hp_lost_at = 0;
        view->respawn_hint_at = 0;
        view->skill_locks = 0;
        view->item_locks = 0;
        view->teleport_lock = false;
        view->notices = (match_notices_t){
            .hp_threshold = view->notices.hp_threshold, .enabled = view->notices.enabled,
        };
        view->inventory_gap = true;
        return;
    }
    if (new_match(&view->last, match)) {
        uint8_t hp = view->notices.hp_threshold;
        uint32_t enabled = view->notices.enabled;
        match_view_init(view);
        match_view_notice_policy(view, hp, enabled);
    }
    objectives_accept(&view->objective_history, match, view->last.phase == MATCH_LIVE &&
        (!view->last_at || received_at - view->last_at >= CONTINUITY_US));
    if (match->phase == MATCH_LIVE) {
        if (!view->last_at || match_feed_state(received_at - view->last_at) != MATCH_FEED_FRESH) {
            view->last_hits = GSI_UNKNOWN;
        }
        accept_farm(view, match);
    }
    if ((match->phase == MATCH_LIVE || match->phase == MATCH_FINISHED) && match->gpm > view->peak_gpm) {
        view->peak_gpm = match->gpm;
    }
    bool recent = view->last_at && received_at - view->last_at < CONTINUITY_US;
    bool continuous = recent && match->phase == MATCH_LIVE && view->last.phase == MATCH_LIVE;
    const bool fresh = continuous && match_feed_state(received_at - view->last_at) == MATCH_FEED_FRESH;
    accept_visuals(view, match, received_at, fresh);
    accept_locks(view, match, received_at, continuous);
    if (match->phase == MATCH_LIVE && view->lh_at_10 == GSI_UNKNOWN && match->last_hits >= 0 &&
        (match->clock == 600 || (continuous && match->clock > 600 && match->clock <= 602 &&
         view->last.clock >= 598 && view->last.clock < 600 && view->last.last_hits == match->last_hits))) {
        view->lh_at_10 = match->last_hits;
        view->lh_at_10_at = received_at;
    }
    accept_hints(view, match, received_at, continuous);
    bool inventory_playing = (match->phase == MATCH_LIVE || match->phase == MATCH_PRE_GAME) &&
        (view->last.phase == MATCH_LIVE || view->last.phase == MATCH_PRE_GAME);
    int prior_slots[GSI_OWNED_SLOTS];
    bool track_new = track_items(view, match, recent && inventory_playing, prior_slots);
    match_notices_accept(&view->notices, &view->last, match,
        continuous && !match->paused && !view->last.paused,
        match_feed_state(received_at - view->last_at) == MATCH_FEED_FRESH,
        track_new ? prior_slots : NULL, received_at);
    if (continuous && !view->last.paused && !match->paused && view->last.alive != 0 && match->alive != 0) {
        for (int i = 0; i < GSI_ABILITY_SLOTS; ++i) {
            accept_ready(&view->ability_ready_at[i], &view->last.abilities[i], &match->abilities[i],
                match->abilities[i].ultimate, received_at);
            if (view->ability_ready_at[i] == received_at && fresh)
                remember_fight_ready(view, KEY_ULT, match->abilities[i].icon, received_at);
        }
        for (int i = 0; i < GSI_ITEM_SLOTS; ++i) {
            accept_ready(&view->item_ready_at[i], &view->last.items[i], &match->items[i],
                match_item_is_blink(match->items[i].icon) || match->items[i].icon == icon_id("item_black_king_bar"),
                received_at);
            if (view->item_ready_at[i] == received_at && fresh) {
                int key = match_item_is_blink(match->items[i].icon) ? KEY_BLINK : KEY_BKB;
                remember_fight_ready(view, key, match->items[i].icon, received_at);
            }
        }
        accept_ready(&view->teleport_ready_at, &view->last.teleport, &match->teleport,
            match_teleport_state(match).state == KEY_READY, received_at);
    } else {
        memset(view->ability_ready_at, 0, sizeof(view->ability_ready_at));
        memset(view->item_ready_at, 0, sizeof(view->item_ready_at));
        view->teleport_ready_at = 0;
    }
    uint64_t prior_id = view->last.match_id;
    if (match->phase == MATCH_FINISHED) {
        if (!view->finished_at) {
            view->finished_at = received_at;
        }
        view->last = view->last.phase != MATCH_IDLE ? complete_match(match, &view->last) : *match;
    } else {
        view->finished_at = 0;
        if (match->inventory_mask) {
            view->last = *match;
        } else {
            // Retain ownership through a packet that omits the entire items block.
            uint32_t mask = view->last.inventory_mask;
            uint32_t inventory[GSI_OWNED_SLOTS];
            memcpy(inventory, view->last.inventory, sizeof(inventory));
            view->last = *match;
            view->last.inventory_mask = mask;
            memcpy(view->last.inventory, inventory, sizeof(inventory));
        }
    }
    if (!view->last.match_id) {
        view->last.match_id = prior_id;
    }
    view->last_at = received_at;
}

bool match_view_record(const match_view_t *view, match_record_t *record)
{
    if (view->last.phase != MATCH_FINISHED || !view->last.match_id || !view->last.hero_icon ||
        (view->last.gpm < 0 && view->lh_at_10 < 0)) {
        return false;
    }
    *record = (match_record_t){view->last.match_id, view->last.gpm, view->lh_at_10};
    return true;
}

match_delta_t match_record_compare(const match_record_t *current, const match_record_t *previous)
{
    if (!previous->match_id || current->match_id == previous->match_id) {
        return (match_delta_t){GSI_UNKNOWN, GSI_UNKNOWN};
    }
    return (match_delta_t){
        current->gpm >= 0 && previous->gpm >= 0 ? current->gpm - previous->gpm : GSI_UNKNOWN,
        current->lh_at_10 >= 0 && previous->lh_at_10 >= 0 ? current->lh_at_10 - previous->lh_at_10 : GSI_UNKNOWN,
    };
}

uint8_t match_history_update(hero_history_t *history, match_record_t record)
{
    if (!record.match_id || history->last.match_id >= record.match_id) return 0;
    uint8_t records = 0;
    if (record.gpm >= 0 && record.gpm > history->best_gpm) {
        if (history->best_gpm >= 0) records |= RECORD_GPM;
        history->best_gpm = record.gpm;
    }
    if (record.lh_at_10 >= 0 && record.lh_at_10 > history->best_lh_at_10) {
        if (history->best_lh_at_10 >= 0) records |= RECORD_LH_AT_10;
        history->best_lh_at_10 = record.lh_at_10;
    }
    history->last = record;
    return records;
}

void match_view_live_comparison(const match_view_t *view, const hero_history_t *history,
    int64_t now, match_signals_t *signals)
{
    if (view->last.phase != MATCH_LIVE || view->last.paused || !view->last.match_id ||
        !history->last.match_id || history->last.match_id >= view->last.match_id ||
        history->last.lh_at_10 < 0 || view->lh_at_10 < 0 ||
        !view->lh_at_10_at || now - view->lh_at_10_at >= INT64_C(5500000)) return;
    signals->live_lh_delta = view->lh_at_10 - history->last.lh_at_10;
    signals->live_lh_hint = true;
}

void match_view_tick(match_view_t *view, int64_t now)
{
    match_notices_tick(&view->notices, now);
}

bool match_view_summary_active(const match_view_t *view, int64_t now)
{
    return view->finished_at != 0 && now - view->finished_at < SUMMARY_US;
}

const match_t *match_view_last_summary(const match_view_t *view)
{
    return view->last.phase == MATCH_FINISHED ? &view->last : NULL;
}

static uint8_t glow(int64_t started_at, int64_t now, bool *animating)
{
    int64_t elapsed = now - started_at;
    if (!started_at || elapsed >= PULSE_US) {
        return 0;
    }
    *animating = true;
    int64_t ramp = elapsed < INT64_C(120000) ? elapsed * 3 : PULSE_US - elapsed;
    return (uint8_t)(ramp * ramp * 240 / (INT64_C(360000) * 360000));
}

static uint8_t cooldown_progress(const action_visual_t *visual, int seconds)
{
    if (visual->cooldown_span <= 0 || seconds <= 0 || seconds > visual->cooldown_span) return 0;
    return (uint8_t)(((int64_t)seconds * 100 + visual->cooldown_span - 1) / visual->cooldown_span);
}

match_signals_t match_view_signals(const match_view_t *view, int64_t now)
{
    match_signals_t signals = {
        .notice = view->notices.active.notice,
        .fight = now < view->notices.fight_until ? view->notices.fight : (fight_delta_t){0},
        .skill_locks = view->skill_locks, .item_locks = view->item_locks, .teleport_lock = view->teleport_lock,
        .best_last_hits = view->best_last_hits, .best_minute = view->best_minute,
        .farm_last_minute = view->minute,
        .peak_gpm = view->peak_gpm,
        .buyback_ready_hint = view->buyback_hint_at != 0 && now - view->buyback_hint_at < HINT_US,
        .teleport_empty_hint = view->teleport_hint_at != 0 && now - view->teleport_hint_at < HINT_US,
        .respawn_hint = view->respawn_hint_at != 0 && now - view->respawn_hint_at < RESPAWN_HINT_US,
        .comparison = view->comparison,
        .records = view->records,
        .objectives = objectives_view(&view->objective_history, &view->last),
    };
    if (view->lead_at && now - view->lead_at < LEAD_HINT_US) signals.lead_flash = view->last_leader;
    for (int i = 0; i < 3; ++i) {
        if (now < view->notices.fight_until && view->fight_ready_at[i] >= view->notices.fight_started)
            signals.fight_ready_icons[i] = view->fight_ready_icons[i];
    }
    memcpy(signals.farm, view->farm, sizeof(signals.farm));
    memcpy(signals.item_clock, view->item_clock, sizeof(signals.item_clock));
    for (int i = 0; i < GSI_ABILITY_SLOTS; ++i) {
        signals.ability_glow[i] = glow(view->ability_ready_at[i], now, &signals.animating);
        if (view->skill_visual[i].leveled_at && view->last.abilities[i].level <= UINT8_MAX && !view->last.paused &&
            now - view->skill_visual[i].leveled_at < LEVEL_HINT_US)
            signals.skill_levels[i] = (uint8_t)view->last.abilities[i].level;
        signals.skill_progress[i] = cooldown_progress(&view->skill_visual[i], view->last.abilities[i].cooldown);
    }
    for (int i = 0; i < GSI_ITEM_SLOTS; ++i) {
        signals.item_glow[i] = glow(view->item_ready_at[i], now, &signals.animating);
        signals.item_progress[i] = cooldown_progress(&view->item_visual[i], view->last.items[i].cooldown);
    }
    signals.teleport_glow = glow(view->teleport_ready_at, now, &signals.animating);
    signals.teleport_progress = cooldown_progress(&view->teleport_visual, view->last.teleport.cooldown);
    signals.low_hp = view->notices.low_hp_latched && view->last.alive == 1 &&
        view->last.health >= 0 && view->last.max_health > 0 &&
        (int64_t)view->last.health * 100 < (int64_t)view->last.max_health * view->notices.hp_threshold;
    int64_t age = now - view->notices.low_hp_at;
    int64_t damage_age = now - view->hp_lost_at;
    if (view->hp_lost_at && damage_age < HP_TRAIL_US) {
        signals.hp_trail_from = view->hp_trail_from;
        signals.hp_lost = view->hp_trail_from - view->last.health;
        signals.hp_trail_opacity = (uint8_t)(255 * (HP_TRAIL_US - damage_age) / HP_TRAIL_US);
        signals.animating = true;
    }
    if (view->notices.low_hp_at && age < 720000) {
        signals.animating = true;
        signals.hp_glow = (uint8_t)(age < 90000 ? 255 * age / 90000 :
            255 * (720000 - age) / 630000);
    }
    return signals;
}

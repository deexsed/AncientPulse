#include "match_view.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "icons.h"

#define CHECK(condition) do { if (!(condition)) { \
    fprintf(stderr, "line %d: %s\n", __LINE__, #condition); \
    return EXIT_FAILURE; \
} } while (0)

static int test_notices_and_items(void)
{
    match_view_t view;
    match_view_init(&view);
    const uint32_t blink = icon_id("item_blink");
    const uint32_t bkb = icon_id("item_black_king_bar");
    match_t match = {
        .phase = MATCH_LIVE, .match_id = 100, .alive = 1, .health = 400, .max_health = 1000,
        .clock = 59, .level = 7, .kills = 3, .assists = 4, .inventory_mask = 0x1ffff,
        .inventory = {blink},
    };
    match_view_accept(&view, &match, 1000000);
    match_view_tick(&view, 1000000);
    CHECK(view.notices.active.notice.kind == NOTICE_NONE && view.item_clock[0] == GSI_UNKNOWN);

    match.inventory[0] = 0;
    match.inventory[9] = blink;
    match_view_accept(&view, &match, 1100000);
    match_view_tick(&view, 1100000);
    CHECK(view.notices.active.notice.kind == NOTICE_NONE);

    match.inventory[1] = bkb;
    match.items[1] = (action_t){.name = "BKB", .icon = bkb};
    match.clock = 62;
    match_view_accept(&view, &match, 1200000);
    match_view_tick(&view, 1200000);
    CHECK(view.notices.active.notice.kind == NOTICE_ITEM);
    CHECK(view.notices.active.notice.value == 1 && view.item_clock[1] == 62);
    CHECK(view.notices.active.notice.items[0].icon == bkb && view.notices.active.notice.items[0].clock == 62);

    match.inventory[1] = 0;
    match.inventory[2] = bkb;
    match.clock = 63;
    match_view_accept(&view, &match, 1300000);
    CHECK(view.item_clock[2] == 62 && view.notices.count == 0);

    // Missing inventory must not cause a new-item alert on repopulation.
    uint32_t mask = match.inventory_mask;
    match.inventory_mask = 0;
    match_view_accept(&view, &match, 1350000);
    match.inventory_mask = mask;
    match.inventory[2] = 0;
    match.inventory[6] = bkb;
    match_view_accept(&view, &match, 1400000);
    CHECK(view.item_clock[6] == 62 && view.notices.count == 0);

    match.health = 240;
    ++match.kills;
    ++match.level;
    match.assists += 2;
    match_view_accept(&view, &match, 1500000);
    CHECK(view.notices.active.notice.kind == NOTICE_ITEM);
    CHECK(match_view_signals(&view, 1590000).low_hp && match_view_signals(&view, 1590000).hp_glow == 255);
    match.health = 200;
    match_view_accept(&view, &match, 2400000);
    CHECK(view.notices.low_hp_at == 1500000);

    match_view_tick(&view, 3500000);
    CHECK(match_view_signals(&view, 3500000).fight.kills == 1);
    CHECK(match_view_signals(&view, 3500000).fight.assists == 2);
    CHECK(view.notices.active.notice.kind == NOTICE_LEVEL && view.notices.active.notice.value == 8);
    CHECK(!match_view_signals(&view, 3900000).fight.kills);
    match_view_tick(&view, 5250000);
    CHECK(view.notices.active.notice.kind == NOTICE_NONE);
    match_view_tick(&view, 7000000);
    CHECK(view.notices.active.notice.kind == NOTICE_NONE);

    match.health = 350;
    match_view_accept(&view, &match, 7100000);
    match.health = 240;
    match_view_accept(&view, &match, 7200000);
    CHECK(view.notices.low_hp_at == 1500000);
    match.health = 360;
    match_view_accept(&view, &match, 7300000);
    match.health = 243;
    match_view_accept(&view, &match, 7400000);
    CHECK(view.notices.low_hp_at == 7400000 && view.notices.active.notice.kind == NOTICE_NONE);

    match.health = 500;
    match.kills += 3;
    match.inventory[2] = blink;
    match.clock = 100;
    match_view_accept(&view, &match, 17000000);
    match_view_tick(&view, 17000000);
    CHECK(view.notices.active.notice.kind == NOTICE_NONE && view.item_clock[2] == GSI_UNKNOWN);
    CHECK(view.item_clock[6] == 62);

    // A second copy is a new item even when the original is moved back from stash.
    match.inventory[9] = 0;
    match.inventory[0] = blink;
    match.inventory[1] = blink;
    match.clock = 101;
    match_view_accept(&view, &match, 17400000);
    match_view_tick(&view, 17400000);
    CHECK(view.notices.active.notice.kind == NOTICE_ITEM && view.notices.active.notice.value == 1);
    CHECK(view.item_clock[0] == GSI_UNKNOWN && view.item_clock[1] == 101);
    match.match_id = 101;
    match_view_accept(&view, &match, 18000000);
    CHECK(view.item_clock[1] == GSI_UNKNOWN && view.notices.active.notice.kind == NOTICE_NONE);
    return 0;
}

static int test_key_actions_and_priority(void)
{
    match_t match = {.phase = MATCH_LIVE, .alive = 1, .health = 500, .max_health = 1000};
    match.abilities[0] = (action_t){.ultimate = true, .passive = true, .level = 1, .can_cast = 1};
    match.abilities[1] = (action_t){.ultimate = true, .level = 0, .can_cast = 0};
    match.items[0] = (action_t){.icon = icon_id("item_black_king_bar"), .cooldown = 71};
    match.items[1] = (action_t){.icon = icon_id("item_swift_blink"), .can_cast = 0};
    key_action_t keys[KEY_ACTION_COUNT];
    match_key_actions(&match, keys);
    CHECK(keys[KEY_ULT].state == KEY_UNLEARNED && keys[KEY_BLINK].state == KEY_BLOCKED);
    CHECK(keys[KEY_BKB].state == KEY_COOLDOWN && keys[KEY_BKB].seconds == 71);
    CHECK(keys[KEY_TP].state == KEY_UNKNOWN);
    match.inventory_mask = UINT32_C(1) << GSI_TELEPORT_SLOT;
    CHECK(match_teleport_state(&match).state == KEY_EMPTY);
    match.teleport = (action_t){.name = "TP", .charges = 2, .can_cast = 1};
    CHECK(match_teleport_state(&match).state == KEY_READY);
    CHECK(match_feed_state(2999999) == MATCH_FEED_FRESH);
    CHECK(match_feed_state(3000000) == MATCH_FEED_STALE);
    CHECK(match_feed_state(7999999) == MATCH_FEED_STALE);
    CHECK(match_feed_state(8000000) == MATCH_FEED_LOST);

    match_view_t view;
    match_view_init(&view);
    match_view_accept(&view, &match, 1000000);
    ++match.assists;
    match_view_accept(&view, &match, 1200000);
    match_view_tick(&view, 1200000);
    CHECK(view.notices.active.notice.kind == NOTICE_ASSIST);
    ++match.assists;
    match.health = 200;
    match_view_accept(&view, &match, 1400000);
    CHECK(view.notices.active.notice.value == 2 && match_view_signals(&view, 1500000).low_hp);
    ++match.deaths;
    match.alive = 0;
    match_view_accept(&view, &match, 1600000);
    match_view_tick(&view, 1600000);
    const match_signals_t recap = match_view_signals(&view, 1600000);
    CHECK(recap.fight.deaths == 1 && recap.fight.assists == 2 && !recap.low_hp);
    return 0;
}

static int test_lock_and_pause(void)
{
    match_view_t view;
    match_view_init(&view);
    match_t match = {
        .phase = MATCH_LIVE, .match_id = 100, .alive = 1, .clock = 102,
        .buyback_cooldown = 84,
    };
    match.abilities[0] = (action_t){.icon = 1, .level = 1, .can_cast = 1};
    match.items[0] = (action_t){.icon = 2, .level = GSI_UNKNOWN, .can_cast = 1};
    match.teleport = (action_t){.icon = 3, .level = GSI_UNKNOWN, .charges = 2, .can_cast = 1};
    match_view_accept(&view, &match, 1000000);
    match.abilities[0].can_cast = match.items[0].can_cast = match.teleport.can_cast = 0;
    match_view_accept(&view, &match, 1500000);
    match_signals_t signals = match_view_signals(&view, 1500000);
    CHECK(!signals.skill_locks && !signals.item_locks && !signals.teleport_lock);
    match_view_accept(&view, &match, 2000000);
    signals = match_view_signals(&view, 2000000);
    CHECK(signals.skill_locks == 1 && signals.item_locks == 1 && signals.teleport_lock);
    match.items[0].icon = 4;
    match.abilities[0].cooldown = 7;
    match_view_accept(&view, &match, 2500000);
    signals = match_view_signals(&view, 2500000);
    CHECK(!signals.skill_locks && !signals.item_locks);
    match.clock = 104;
    match.abilities[0].cooldown = 5;
    match.buyback_cooldown = 82;
    match.paused = true;
    match_view_hold_pause(&view, &match, 3000000);
    CHECK(match.clock == 102 && match.abilities[0].cooldown == 7 && match.buyback_cooldown == 84);
    match_view_accept(&view, &match, 3000000);
    CHECK(!match_view_signals(&view, 3000000).teleport_lock);
    return 0;
}

static int test_context_hints(void)
{
    match_view_t view;
    match_view_init(&view);
    match_t match = {
        .phase = MATCH_LIVE, .match_id = 100, .gold = 1000,
        .buyback_cost = 900, .buyback_cooldown = 5,
        .teleport = {.name = "TP", .charges = 1},
        .inventory_mask = UINT32_C(1) << GSI_TELEPORT_SLOT,
    };
    match_view_accept(&view, &match, 1000000);
    match_signals_t signals = match_view_signals(&view, 1000000);
    CHECK(!signals.buyback_ready_hint && !signals.teleport_empty_hint);

    match.buyback_cooldown = 0;
    match.teleport.charges = 0;
    match.teleport.cooldown = 30;
    match_view_accept(&view, &match, 2000000);
    signals = match_view_signals(&view, 2000000);
    CHECK(signals.buyback_ready_hint && signals.teleport_empty_hint);
    match_view_accept(&view, &match, 4000000);
    CHECK(match_view_signals(&view, 5999999).buyback_ready_hint);
    signals = match_view_signals(&view, 6000000);
    CHECK(!signals.buyback_ready_hint && !signals.teleport_empty_hint);

    match.gold = 850;
    match.teleport.charges = 1;
    match_view_accept(&view, &match, 6000000);
    match.gold = 920;
    match.teleport = (action_t){0};
    match_view_accept(&view, &match, 6500000);
    signals = match_view_signals(&view, 6500000);
    CHECK(signals.buyback_ready_hint && signals.teleport_empty_hint);

    match.gold = GSI_UNKNOWN;
    match.inventory_mask = 0;
    match_view_accept(&view, &match, 7000000);
    signals = match_view_signals(&view, 7000000);
    CHECK(!signals.buyback_ready_hint && !signals.teleport_empty_hint);
    match.gold = 950;
    match.inventory_mask = UINT32_C(1) << GSI_TELEPORT_SLOT;
    match_view_accept(&view, &match, 8000000);
    signals = match_view_signals(&view, 8000000);
    CHECK(!signals.buyback_ready_hint && !signals.teleport_empty_hint);

    match.gold = 0;
    match.teleport = (action_t){.name = "TP", .charges = 1};
    match_view_accept(&view, &match, 9000000);
    match.gold = 950;
    match.teleport.charges = 0;
    match_view_accept(&view, &match, 12000000);
    signals = match_view_signals(&view, 12000000);
    CHECK(!signals.buyback_ready_hint && !signals.teleport_empty_hint);

    match.gold = 0;
    match.teleport.charges = 1;
    match_view_accept(&view, &match, 13000000);
    match.gold = 950;
    match.teleport.charges = 0;
    match.paused = true;
    match_view_accept(&view, &match, 14000000);
    signals = match_view_signals(&view, 14000000);
    CHECK(!signals.buyback_ready_hint && !signals.teleport_empty_hint);
    return 0;
}

static int test_trail_storage_and_comparison(void)
{
    match_view_t view;
    match_view_init(&view);
    match_record_t record;
    const uint32_t blink = icon_id("item_arcane_blink");
    const uint32_t bkb = icon_id("item_black_king_bar");
    match_t match = {
        .phase = MATCH_LIVE, .match_id = 101, .hero_icon = icon_id("npc_dota_hero_axe"),
        .alive = 1, .health = 1500, .max_health = 2000, .gpm = 520, .clock = 599,
        .last_hits = 83, .inventory_mask = 0x1ffff,
        .inventory = {[GSI_BACKPACK_FIRST] = blink, [GSI_STASH_FIRST] = bkb},
    };
    key_action_t keys[KEY_ACTION_COUNT];
    match_key_actions(&match, keys);
    CHECK(keys[KEY_BLINK].state == KEY_BAG && keys[KEY_BKB].state == KEY_STASH);
    match.items[0] = (action_t){.icon = blink, .cooldown = 17};
    match_key_actions(&match, keys);
    CHECK(keys[KEY_BLINK].state == KEY_COOLDOWN && keys[KEY_BLINK].seconds == 17);
    match_view_accept(&view, &match, 1000000);
    CHECK(!match_view_record(&view, &record));

    match.clock = 601;
    match.health = 1120;
    match_view_accept(&view, &match, 2000000);
    match_signals_t signals = match_view_signals(&view, 2100000);
    CHECK(signals.hp_trail_from == 1500 && signals.hp_lost == 380 && signals.hp_trail_opacity > 0);
    CHECK(!match_view_signals(&view, 3200000).hp_lost);
    CHECK(view.lh_at_10 == 83);
    match.alive = 0;
    match_view_accept(&view, &match, 3500000);
    match.alive = 1;
    match.health = 1800;
    match_view_accept(&view, &match, 4200000);
    CHECK(match_view_signals(&view, 4300000).respawn_hint);
    match.health = 1250;
    match_view_accept(&view, &match, 4600000);
    CHECK(!match_view_signals(&view, 4700000).respawn_hint && match_view_signals(&view, 4700000).hp_lost == 550);

    match.phase = MATCH_FINISHED;
    match_view_accept(&view, &match, 5000000);
    CHECK(match_view_record(&view, &record) && record.match_id == 101 && record.lh_at_10 == 83);
    match_record_t previous = {100, 450, 78};
    match_delta_t delta = match_record_compare(&record, &previous);
    CHECK(delta.gpm == 70 && delta.lh_at_10 == 5);
    CHECK(match_record_compare(&record, &record).gpm == GSI_UNKNOWN);
    previous.lh_at_10 = GSI_UNKNOWN;
    CHECK(match_record_compare(&record, &previous).lh_at_10 == GSI_UNKNOWN);
    return 0;
}

static int test_farm_feed_gap(void)
{
    match_view_t view;
    match_view_init(&view);
    match_t match = {.phase = MATCH_LIVE, .match_id = 100, .clock = 60, .gpm = 485, .last_hits = 10};
    match_view_accept(&view, &match, 1000000);
    match.clock = 61;
    match.last_hits = 12;
    match_view_accept(&view, &match, 2000000);
    match.clock = 180;
    match.last_hits = 32;
    match.gpm = 521;
    match_view_accept(&view, &match, 10000000);
    CHECK(view.farm[2].gpm == 485 && view.farm[2].last_hits == 2);
    CHECK(view.farm[3].gpm == GSI_UNKNOWN && view.farm[3].last_hits == GSI_UNKNOWN);
    CHECK(view.farm[4].gpm == 521 && view.farm[4].last_hits == GSI_UNKNOWN);
    match.clock = 181;
    match.last_hits = 33;
    match_view_accept(&view, &match, 11000000);
    CHECK(view.farm[4].last_hits == 1);
    return 0;
}

static int test_progress_lead_and_records(void)
{
    match_view_t view;
    match_view_init(&view);
    const uint32_t ult = icon_id("axe_culling_blade");
    match_t match = {
        .phase = MATCH_LIVE, .match_id = 101, .alive = 1, .clock = 598, .last_hits = 83,
        .radiant_score = 5, .dire_score = 4,
        .abilities = {{.icon = ult, .level = 1, .cooldown = 0, .can_cast = 1, .ultimate = true}},
    };
    match_view_accept(&view, &match, 1000000);
    match.clock = 599;
    match.abilities[0].level = 2;
    match.abilities[0].cooldown = 20;
    match.dire_score = 5;
    match_view_accept(&view, &match, 1500000);
    match_signals_t s = match_view_signals(&view, 1500000);
    CHECK(s.skill_levels[0] == 2 && s.skill_progress[0] == 100 && s.lead_flash == TEAM_UNKNOWN);

    match.clock = 600;
    match.abilities[0].cooldown = 15;
    match.dire_score = 6;
    match_view_accept(&view, &match, 2000000);
    s = match_view_signals(&view, 2000000);
    CHECK(s.skill_progress[0] == 75 && s.lead_flash == TEAM_DIRE);
    hero_history_t history = {.last = {100, 490, 73}, .best_gpm = 500, .best_lh_at_10 = 77};
    match_view_live_comparison(&view, &history, 2000000, &s);
    CHECK(s.live_lh_hint && s.live_lh_delta == 10);
    s = match_view_signals(&view, 7500000);
    match_view_live_comparison(&view, &history, 7500000, &s);
    CHECK(!s.live_lh_hint);

    match.clock = 601;
    match.kills = 1;
    match.assists = 2;
    match.abilities[0].cooldown = 0;
    match_view_accept(&view, &match, 2500000);
    s = match_view_signals(&view, 2500000);
    CHECK(s.fight_ready_icons[KEY_ULT] == ult && !s.skill_progress[0]);
    CHECK(!match_view_signals(&view, 5000000).fight_ready_icons[KEY_ULT]);

    match.abilities[0].cooldown = 8;
    match_view_accept(&view, &match, 6000000);
    CHECK(!match_view_signals(&view, 6000000).skill_progress[0]);
    CHECK(!match_view_signals(&view, 6000000).lead_flash);
    match_record_t record = {101, 550, 75};
    CHECK(match_history_update(&history, record) == RECORD_GPM);
    CHECK(history.best_gpm == 550 && history.best_lh_at_10 == 77 && history.last.lh_at_10 == 75);
    CHECK(!match_history_update(&history, (match_record_t){100, 999, 99}));
    CHECK(history.best_gpm == 550 && history.last.match_id == 101);
    return 0;
}

static int test_objectives(void)
{
    match_view_t view;
    match_view_init(&view);
    match_t match = {.match_id = 42, .phase = MATCH_PRE_GAME, .clock = -5,
        .objectives = {.standard_schedule = true, .game_time = 5}};
    match_view_accept(&view, &match, 1000000);
    CHECK(!match_view_signals(&view, 1000000).objectives.show);
    match.phase = MATCH_LIVE;
    match.clock = 112;
    match.objectives.game_time = 122;
    match_view_accept(&view, &match, 2000000);
    objective_view_t panel = match_view_signals(&view, 2000000).objectives;
    CHECK(panel.show && panel.water && panel.river.seconds == 8);
    CHECK(panel.tormentor.seconds == 788 && panel.bounty.seconds == 128 && panel.lotus.seconds == 68);

    match.clock = 900;
    match.objectives.game_time = 950;
    match.objectives.event_count = 5;
    match.objectives.events[0] = (objective_event_t){900, OBJECTIVE_ROSHAN_KILLED};
    match.objectives.events[1] = (objective_event_t){910, OBJECTIVE_AEGIS_PICKED_UP};
    match.objectives.events[2] = (objective_event_t){932, OBJECTIVE_TORMENTOR_KILLED};
    match.objectives.events[3] = match.objectives.events[0];
    match.objectives.events[4] = (objective_event_t){960, OBJECTIVE_ROSHAN_KILLED}; // Future timestamp.
    match_view_accept(&view, &match, 3000000);
    panel = match_view_signals(&view, 3000000).objectives;
    CHECK(panel.show && !panel.water && panel.roshan.kind == TIMER_RANGE);
    CHECK(panel.roshan.seconds == 370 && panel.roshan.upper_seconds == 550);
    CHECK(panel.aegis.kind == TIMER_MAXIMUM && panel.aegis.seconds == 260 && panel.tormentor.seconds == 582);
    match_view_accept(&view, &match, 4000000);
    CHECK(!view.objective_history.roshan[1]);

    match.objectives.events[4] = (objective_event_t){949, OBJECTIVE_AEGIS_DENIED};
    match_view_accept(&view, &match, 5000000);
    CHECK(match_view_signals(&view, 5000000).objectives.aegis.kind == TIMER_NONE);
    match.paused = true;
    match_view_accept(&view, &match, 6000000);
    CHECK(!match_view_signals(&view, 6000000).objectives.show);

    match.paused = false;
    match.objectives.event_count = 0;
    match.objectives.roshan = OBJECTIVE_STATE_WINDOW;
    match.objectives.roshan_seconds = 50;
    match.objectives.tormentor = OBJECTIVE_STATE_ALIVE;
    match_view_accept(&view, &match, 7000000);
    panel = match_view_signals(&view, 7000000).objectives;
    CHECK(panel.roshan.kind == TIMER_WINDOW && panel.roshan.seconds == 50 && panel.tormentor.kind == TIMER_ALIVE);

    match.match_id = 43;
    match.objectives = (objective_feed_t){.standard_schedule = true, .game_time = 950};
    match_view_accept(&view, &match, 8000000);
    CHECK(match_view_signals(&view, 8000000).objectives.roshan.kind == TIMER_NONE);
    return 0;
}

int main(void)
{
    match_view_t view;
    match_view_init(&view);
    match_t match = {
        .phase = MATCH_LIVE, .match_id = 100, .team = TEAM_RADIANT,
        .alive = 1, .clock = 50, .last_hits = 10, .gpm = 230,
        .kills = 5, .deaths = 2, .assists = 9, .net_worth = 10900,
    };
    match.abilities[0] = (action_t){
        .icon = icon_id("axe_culling_blade"), .level = 1, .ultimate = true, .cooldown = 1,
    };
    match.abilities[1] = (action_t){
        .icon = icon_id("axe_battle_hunger"), .level = 1, .cooldown = 1,
    };
    match.items[0] = (action_t){
        .icon = icon_id("item_swift_blink"), .level = GSI_UNKNOWN, .cooldown = 1,
    };
    match_view_accept(&view, &match, 1000000);
    CHECK(view.farm[4].last_hits == GSI_UNKNOWN && view.farm[4].gpm == 230);
    CHECK(!match_view_signals(&view, 1100000).animating);

    match.clock = 56;
    match.last_hits = 12;
    match.gpm = 251;
    match.abilities[0].cooldown = match.abilities[1].cooldown = match.items[0].cooldown = 0;
    match.abilities[0].can_cast = match.abilities[1].can_cast = match.items[0].can_cast = 1;
    match_view_accept(&view, &match, 2000000);
    CHECK(view.farm[4].last_hits == 2 && view.farm[4].gpm == 251);
    CHECK(view.best_last_hits == 2 && view.best_minute == 0 && view.peak_gpm == 251);
    match_signals_t signals = match_view_signals(&view, 2120000);
    CHECK(signals.animating && signals.ability_glow[0] > 200 && signals.item_glow[0] > 200);
    CHECK(signals.ability_glow[1] == 0);
    match_view_accept(&view, &match, 2200000);
    CHECK(!match_view_signals(&view, 2480000).animating);

    match.clock = 60;
    match.last_hits = 13;
    match.gpm = 275;
    match_view_accept(&view, &match, 3000000);
    CHECK(view.farm[3].last_hits == 2 && view.farm[3].gpm == 251);
    CHECK(view.farm[4].last_hits == 1 && view.farm[4].gpm == 275);
    match.clock = 190;
    match.last_hits = 24;
    match_view_accept(&view, &match, 4000000);
    CHECK(view.farm[3].last_hits == GSI_UNKNOWN && view.farm[4].last_hits == GSI_UNKNOWN);
    CHECK(view.best_last_hits == 2 && view.peak_gpm == 275);

    match.abilities[0].can_cast = 0;
    match.net_worth_estimated = true;
    match_view_accept(&view, &match, 4100000);
    match.abilities[0].can_cast = 1;
    match_view_accept(&view, &match, 4200000);
    CHECK(!match_view_signals(&view, 4300000).animating);

    match_t finished = {
        .phase = MATCH_FINISHED, .match_id = 100, .winner = TEAM_RADIANT,
        .clock = GSI_UNKNOWN, .kills = GSI_UNKNOWN, .deaths = GSI_UNKNOWN,
        .assists = GSI_UNKNOWN, .gpm = GSI_UNKNOWN, .net_worth = GSI_UNKNOWN,
    };
    strcpy(view.last.hero, "AXE");
    view.last.hero_icon = icon_id("npc_dota_hero_axe");
    CHECK(match_view_last_summary(&view) == NULL);
    match_view_accept(&view, &finished, 5000000);
    CHECK(view.last.team == TEAM_RADIANT && view.last.winner == TEAM_RADIANT);
    CHECK(view.last.clock == 190 && view.last.kills == 5 && view.last.net_worth == 10900);
    CHECK(view.last.net_worth_estimated);
    finished.clock = 249;
    finished.net_worth = 11000;
    match_view_accept(&view, &finished, 6000000);
    CHECK(view.last.net_worth == 11000 && !view.last.net_worth_estimated);
    match_view_accept(&view, &(match_t){.phase = MATCH_IDLE}, 0);
    CHECK(match_view_summary_active(&view, 16999999));
    CHECK(!match_view_summary_active(&view, 17000000));
    CHECK(view.last.phase == MATCH_FINISHED && view.last.gpm == 275);
    CHECK(view.last.clock == 249 && match_view_signals(&view, 7000000).farm_last_minute == 3);
    const match_t *last_summary = match_view_last_summary(&view);
    CHECK(last_summary && strcmp(last_summary->hero, "AXE") == 0 && last_summary->hero_icon != 0);

    match.match_id = 101;
    match.clock = 1;
    match.last_hits = 0;
    match_view_accept(&view, &match, 18000000);
    CHECK(!match_view_summary_active(&view, 18000001));
    CHECK(match_view_last_summary(&view) == NULL);
    CHECK(view.farm[3].gpm == GSI_UNKNOWN && view.farm[4].last_hits == GSI_UNKNOWN);
    return test_notices_and_items() || test_key_actions_and_priority() ||
        test_context_hints() || test_trail_storage_and_comparison() || test_farm_feed_gap() ||
        test_lock_and_pause() || test_progress_lead_and_records() || test_objectives();
}

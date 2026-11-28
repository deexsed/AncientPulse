#include "match_view.h"

#include <stdio.h>
#include <stdlib.h>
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
    CHECK(view.notices.active.notice.kind == NOTICE_LOW_HP && view.notices.active.notice.value == 24);
    CHECK(match_view_signals(&view, 1590000).hp_glow == 255);
    match.health = 200;
    match_view_accept(&view, &match, 2400000);
    CHECK(view.notices.low_hp_at == 1500000);

    match_view_tick(&view, 3500000);
    CHECK(view.notices.active.notice.kind == NOTICE_KILL);
    match_view_tick(&view, 5250000);
    CHECK(view.notices.active.notice.kind == NOTICE_LEVEL && view.notices.active.notice.value == 8);
    match_view_tick(&view, 7000000);
    CHECK(view.notices.active.notice.kind == NOTICE_ASSIST && view.notices.active.notice.value == 2);

    match.health = 350;
    match_view_accept(&view, &match, 7100000);
    match.health = 240;
    match_view_accept(&view, &match, 7200000);
    CHECK(view.notices.low_hp_at == 1500000);
    match.health = 360;
    match_view_accept(&view, &match, 7300000);
    match.health = 243;
    match_view_accept(&view, &match, 7400000);
    CHECK(view.notices.low_hp_at == 7400000 && view.notices.active.notice.kind == NOTICE_LOW_HP);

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
    match_view_accept(&view, &match, 4100000);
    match.abilities[0].can_cast = 1;
    match_view_accept(&view, &match, 4200000);
    CHECK(!match_view_signals(&view, 4300000).animating);

    match_t finished = {
        .phase = MATCH_FINISHED, .match_id = 100, .winner = TEAM_RADIANT,
        .clock = GSI_UNKNOWN, .kills = GSI_UNKNOWN, .deaths = GSI_UNKNOWN,
        .assists = GSI_UNKNOWN, .gpm = GSI_UNKNOWN, .net_worth = GSI_UNKNOWN,
    };
    match_view_accept(&view, &finished, 5000000);
    CHECK(view.last.team == TEAM_RADIANT && view.last.winner == TEAM_RADIANT);
    CHECK(view.last.clock == 190 && view.last.kills == 5 && view.last.net_worth == 10900);
    match_view_accept(&view, &finished, 6000000);
    match_view_accept(&view, &(match_t){.phase = MATCH_IDLE}, 0);
    CHECK(match_view_summary_active(&view, 16999999));
    CHECK(!match_view_summary_active(&view, 17000000));
    CHECK(view.last.phase == MATCH_FINISHED && view.last.gpm == 275);

    match.match_id = 101;
    match.clock = 1;
    match.last_hits = 0;
    match_view_accept(&view, &match, 18000000);
    CHECK(!match_view_summary_active(&view, 18000001));
    CHECK(view.farm[3].gpm == GSI_UNKNOWN && view.farm[4].last_hits == GSI_UNKNOWN);
    return test_notices_and_items();
}

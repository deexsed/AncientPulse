#include "gsi.h"
#include "icons.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TOKEN "GSIstatExampleToken"
#define AUTH "\"auth\":{\"token\":\"" TOKEN "\"}"
#define LIVE "\"map\":{\"game_state\":\"DOTA_GAMERULES_STATE_GAME_IN_PROGRESS\"}"

#define CHECK(condition) do { if (!(condition)) { \
    fprintf(stderr, "line %d: %s\n", __LINE__, #condition); \
    return EXIT_FAILURE; \
} } while (0)

static gsi_result_t parse(const char *body, match_t *match)
{
    return gsi_parse(body, strlen(body), TOKEN, match);
}

int main(int argc, char **argv)
{
    CHECK(argc == 2);
    FILE *file = fopen(argv[1], "rb");
    CHECK(file != NULL);
    char json[GSI_MAX_BODY + 1];
    size_t length = fread(json, 1, GSI_MAX_BODY, file);
    CHECK(!ferror(file) && feof(file));
    fclose(file);
    json[length] = '\0';

    match_t match = {0};
    CHECK(gsi_valid_token(TOKEN) && !gsi_valid_token("REPLACE_WITH_TOKEN"));
    CHECK(gsi_parse(json, length, TOKEN, &match) == GSI_OK);
    CHECK(match.phase == MATCH_LIVE && match.team == TEAM_RADIANT && match.clock == 1275);
    CHECK(match.match_id == UINT64_C(8400526601));
    CHECK(match.radiant_score == 18 && match.dire_score == 14 && !match.paused);
    CHECK(strcmp(match.hero, "AXE") == 0 && match.level == 15 && match.health == 1612);
    CHECK(match.hero_icon == icon_id("npc_dota_hero_axe"));
    CHECK(match.max_health == 2180 && match.mana == 486 && match.max_mana == 740);
    CHECK(match.kills == 7 && match.deaths == 2 && match.assists == 5 && match.last_hits == 148);
    CHECK(match.denies == 13 && match.gold == 1830 && match.net_worth == 11640 && match.gpm == 565);
    CHECK(!match.net_worth_estimated);
    CHECK(match.xpm == 649 && match.buyback_cost == 1000 && match.buyback_cooldown == 0);
    CHECK(strcmp(match.abilities[0].name, "BERSERKE") == 0 && match.abilities[0].cooldown == 6);
    CHECK(match.abilities[0].icon == icon_id("axe_berserkers_call"));
    CHECK(match.abilities[1].can_cast == 1 && match.abilities[2].passive);
    CHECK(match.abilities[3].ultimate && match.abilities[4].name[0] == '\0');
    CHECK(strcmp(match.items[0].name, "BLINK") == 0 && match.items[3].charges == 2);
    CHECK(match.items[0].icon == icon_id("item_blink") && match.items[4].icon == 0);
    CHECK((match.inventory_mask & (UINT32_C(1) << 6)) != 0 &&
        match.inventory[6] == icon_id("item_branches"));
    CHECK((match.inventory_mask & (UINT32_C(1) << 9)) != 0 && match.inventory[9] == 0);
    CHECK(match.items[4].name[0] == '\0' && strcmp(match.items[6].name, "MANA D") == 0);

    CHECK(gsi_parse(json, length, "WrongGSIstatExampleToken", &match) == GSI_FORBIDDEN);
    CHECK(match.phase == MATCH_LIVE && match.gold == 1830);
    CHECK(gsi_parse(json, GSI_MAX_BODY + 1, TOKEN, &match) == GSI_BAD_JSON);
    CHECK(parse("{" AUTH "} {}", &match) == GSI_BAD_JSON);
    CHECK(parse("{" AUTH ",\"evil\":[[[[[[[[[[[[0]]]]]]]]]]]]}", &match) == GSI_BAD_JSON);
    CHECK(parse("{\"auth\":{\"token\":\"" TOKEN "\\u0000x\"}}", &match) == GSI_BAD_JSON);

    CHECK(parse("{" AUTH "," LIVE ",\"player\":{\"team2\":{}}}", &match) == GSI_OK);
    CHECK(match.phase == MATCH_SPECTATOR && match.hero[0] == '\0');
    CHECK(parse("{" AUTH "," LIVE ",\"hero\":{\"alive\":false,\"respawn_seconds\":18}}",
        &match) == GSI_OK);
    CHECK(match.alive == 0 && match.respawn == 18 && match.gold == GSI_UNKNOWN);
    CHECK(match.net_worth == GSI_UNKNOWN && !match.net_worth_estimated);
    CHECK(match.health == GSI_UNKNOWN && match.items[0].name[0] == '\0');
    CHECK(parse("{" AUTH ",\"map\":{\"game_state\":\"DOTA_GAMERULES_STATE_GAME_IN_PROGRESS\","
        "\"name\":\"start\",\"game_time\":1200,\"tormentor_state\":\"respawning\","
        "\"tormentor_state_end_seconds\":34},\"events\":[{\"event_type\":\"chat_message\",\"game_time\":1190},"
        "{\"event_type\":\"roshan_killed\",\"game_time\":1180},{\"event_type\":\"aegis_picked_up\","
        "\"game_time\":1183}]}", &match) == GSI_OK);
    CHECK(match.objectives.standard_schedule && match.objectives.game_time == 1200);
    CHECK(match.objectives.tormentor == OBJECTIVE_STATE_COUNTDOWN && match.objectives.tormentor_seconds == 34);
    CHECK(match.objectives.event_count == 2 && match.objectives.events[0].kind == OBJECTIVE_ROSHAN_KILLED &&
        match.objectives.events[1].kind == OBJECTIVE_AEGIS_PICKED_UP);
    CHECK(parse("{" AUTH "," LIVE ",\"player\":{\"net_worth_estimate\":11640}}", &match) == GSI_OK);
    CHECK(match.net_worth == 11640 && match.net_worth_estimated);
    CHECK(parse("{" AUTH "," LIVE ",\"player\":{\"net_worth\":0,\"net_worth_estimate\":11640}}", &match) == GSI_OK);
    CHECK(match.net_worth == 0 && !match.net_worth_estimated);
    CHECK(parse("{" AUTH "," LIVE ",\"player\":{\"net_worth\":null,\"net_worth_estimate\":1234567}}", &match) == GSI_OK);
    CHECK(match.net_worth == 1234567 && match.net_worth_estimated);
    CHECK(parse("{" AUTH "," LIVE ",\"player\":{\"net_worth_estimate\":1.5}}", &match) == GSI_OK);
    CHECK(match.net_worth == GSI_UNKNOWN && !match.net_worth_estimated);
    CHECK(parse("{" AUTH "," LIVE ",\"player\":{\"net_worth_estimate\":2147483648}}", &match) == GSI_OK);
    CHECK(match.net_worth == GSI_UNKNOWN && !match.net_worth_estimated);
    CHECK(parse("{" AUTH "," LIVE ",\"abilities\":{"
        "\"ability0\":{\"name\":\"plus_high_five\",\"level\":1,\"cooldown\":23},"
        "\"ability1\":{\"name\":\"axe_berserkers_call\",\"level\":4}},"
        "\"items\":{\"teleport0\":{\"name\":\"item_tpscroll\",\"cooldown\":17,"
        "\"can_cast\":false,\"item_charges\":2}}}", &match) == GSI_OK);
    CHECK(match.abilities[0].icon == icon_id("axe_berserkers_call") && match.abilities[1].icon == 0);
    CHECK(match.teleport.icon == icon_id("item_tpscroll") && match.teleport.cooldown == 17 &&
        match.teleport.can_cast == 0 && match.teleport.charges == 2);
    CHECK(match.inventory[GSI_TELEPORT_SLOT] == match.teleport.icon);
    CHECK(parse("{" AUTH "," LIVE ",\"items\":{\"teleport0\":{\"name\":\"item_tpscroll\","
        "\"cooldown\":0,\"can_cast\":true,\"charges\":1}}}", &match) == GSI_OK);
    CHECK(match.teleport.cooldown == 0 && match.teleport.can_cast == 1 && match.teleport.charges == 1);
    CHECK(parse("{" AUTH "," LIVE ",\"items\":{\"teleport0\":{\"name\":\"item_empty\"}}}",
        &match) == GSI_OK);
    CHECK(match.teleport.name[0] == '\0' && match.inventory[GSI_TELEPORT_SLOT] == 0);
    CHECK(match.inventory_mask & (UINT32_C(1) << GSI_TELEPORT_SLOT));
    CHECK(parse("{" AUTH "," LIVE "}", &match) == GSI_OK);
    CHECK(match.teleport.name[0] == '\0' && !(match.inventory_mask & (UINT32_C(1) << GSI_TELEPORT_SLOT)));
    CHECK(parse("{" AUTH ",\"map\":{\"game_state\":\"DOTA_GAMERULES_STATE_PRE_GAME\","
        "\"paused\":true,\"clock_time\":-25}}", &match) == GSI_OK);
    CHECK(match.phase == MATCH_PRE_GAME && match.paused && match.clock == -25);
    CHECK(parse("{" AUTH ",\"map\":{\"game_state\":\"DOTA_GAMERULES_STATE_POST_GAME\","
        "\"win_team\":\"dire\"}}", &match) == GSI_OK);
    CHECK(match.phase == MATCH_FINISHED && match.winner == TEAM_DIRE);
    CHECK(parse("{" AUTH "}", &match) == GSI_OK);
    CHECK(match.phase == MATCH_IDLE);
    return EXIT_SUCCESS;
}

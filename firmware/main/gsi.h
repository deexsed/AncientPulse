#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum {
    GSI_UNKNOWN = -1000000,
    GSI_MAX_BODY = 16 * 1024,
    GSI_ABILITY_SLOTS = 6,
    GSI_ITEM_SLOTS = 7,
    GSI_OWNED_SLOTS = 17,
    GSI_BACKPACK_FIRST = 6,
    GSI_STASH_FIRST = 9,
    GSI_NEUTRAL_SLOT = 15,
    GSI_TELEPORT_SLOT = GSI_OWNED_SLOTS - 1,
    GSI_OBJECTIVE_EVENTS = 16,
};

typedef enum {
    MATCH_IDLE,
    MATCH_DRAFT,
    MATCH_PRE_GAME,
    MATCH_LIVE,
    MATCH_FINISHED,
    MATCH_SPECTATOR,
} match_phase_t;

typedef enum { TEAM_UNKNOWN, TEAM_RADIANT, TEAM_DIRE } team_t;

typedef enum {
    OBJECTIVE_EVENT_NONE, OBJECTIVE_ROSHAN_KILLED, OBJECTIVE_AEGIS_PICKED_UP,
    OBJECTIVE_AEGIS_DENIED, OBJECTIVE_TORMENTOR_KILLED,
} objective_event_kind_t;

typedef enum {
    OBJECTIVE_STATE_UNKNOWN, OBJECTIVE_STATE_ALIVE, OBJECTIVE_STATE_COUNTDOWN,
    OBJECTIVE_STATE_WINDOW, OBJECTIVE_STATE_AEGIS,
} objective_state_t;

typedef struct {
    int game_time;
    objective_event_kind_t kind;
} objective_event_t;

typedef struct {
    int game_time, roshan_seconds, tormentor_seconds;
    objective_state_t roshan, tormentor;
    bool standard_schedule;
    uint8_t event_count;
    objective_event_t events[GSI_OBJECTIVE_EVENTS];
} objective_feed_t;

typedef struct {
    char name[9];
    uint32_t icon;
    int level, cooldown, charges;
    bool passive, ultimate;
    int can_cast;
} action_t;

typedef struct {
    match_phase_t phase;
    team_t team, winner;
    uint64_t match_id;
    bool paused, net_worth_estimated;
    int clock, radiant_score, dire_score, team_score;
    char hero[23];
    uint32_t hero_icon;
    int level, health, max_health, mana, max_mana, alive, respawn;
    int kills, deaths, assists, last_hits, denies, gold, net_worth, gpm, xpm;
    int buyback_cost, buyback_cooldown;
    action_t abilities[GSI_ABILITY_SLOTS], items[GSI_ITEM_SLOTS];
    action_t teleport;
    uint32_t inventory_mask, inventory[GSI_OWNED_SLOTS];
    objective_feed_t objectives;
} match_t;

typedef enum { GSI_OK, GSI_BAD_JSON, GSI_FORBIDDEN } gsi_result_t;

// A complete snapshot is published only after validation and authentication.
gsi_result_t gsi_parse(const char *body, size_t length, const char *token, match_t *match);
bool gsi_valid_token(const char *token);
bool gsi_json_shape_valid(const char *body, size_t length);

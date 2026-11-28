#include "gsi.h"
#include "icons.h"

#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "cJSON.h"

static bool ascii_digit(char c)
{
    return c >= '0' && c <= '9';
}

static bool ascii_letter(char c)
{
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
}

bool gsi_valid_token(const char *token)
{
    size_t length = strlen(token);
    if (length < 16 || length > 64) {
        return false;
    }
    for (size_t i = 0; i < length; ++i) {
        if (!ascii_letter(token[i]) && !ascii_digit(token[i])) {
            return false;
        }
    }
    return true;
}

// Bound cJSON's recursion on the HTTP task and reject embedded NULs.
bool gsi_json_shape_valid(const char *body, size_t length)
{
    int depth = 0;
    bool quoted = false;
    for (size_t i = 0; i < length; ++i) {
        char c = body[i];
        if (c == '\0') {
            return false;
        }
        if (quoted && c == '\\') {
            if (++i == length || body[i] == '\0' ||
                (length - i >= 5 && memcmp(body + i, "u0000", 5) == 0)) {
                return false;
            }
        } else if (c == '"') {
            quoted = !quoted;
        } else if (!quoted) {
            if (c == '{' || c == '[') {
                if (++depth > 12) {
                    return false;
                }
            } else if (c == '}' || c == ']') {
                if (--depth < 0) {
                    return false;
                }
            }
        }
    }
    return !quoted && depth == 0;
}

static const char *string(const cJSON *object, const char *key)
{
    const char *value = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(object, key));
    return value ? value : "";
}

static int number(const cJSON *object, const char *key, int minimum)
{
    double value = cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(object, key));
    return isfinite(value) && value >= minimum && value <= 999999
        ? (int)ceil(value) : GSI_UNKNOWN;
}

static int net_worth(const cJSON *player, const char *key)
{
    const double value = cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(player, key));
    return value >= 0 && value <= INT_MAX && floor(value) == value ? (int)value : GSI_UNKNOWN;
}

static int flag(const cJSON *object, const char *key)
{
    const cJSON *node = cJSON_GetObjectItemCaseSensitive(object, key);
    return cJSON_IsBool(node) ? cJSON_IsTrue(node) : GSI_UNKNOWN;
}

static uint64_t match_id(const cJSON *map)
{
    const cJSON *field = cJSON_GetObjectItemCaseSensitive(map, "matchid");
    const char *text = cJSON_GetStringValue(field);
    if (text) {
        uint64_t value = 0;
        for (; *text; ++text) {
            if (!ascii_digit(*text) || value > (UINT64_MAX - (unsigned)(*text - '0')) / 10) {
                return 0;
            }
            value = value * 10 + (unsigned)(*text - '0');
        }
        return value;
    }
    double value = cJSON_GetNumberValue(field);
    return value > 0 && value <= 9007199254740991.0 && floor(value) == value ?
        (uint64_t)value : 0;
}

static const char *without_prefix(const char *name, const char *prefix)
{
    size_t length = strlen(prefix);
    return strncmp(name, prefix, length) == 0 ? name + length : name;
}

static void display_name(char *out, size_t capacity, const char *name)
{
    size_t i = 0;
    for (; i + 1 < capacity && name[i]; ++i) {
        char c = name[i];
        if (c >= 'a' && c <= 'z') {
            c = (char)(c - 'a' + 'A');
        }
        out[i] = ascii_letter(c) || ascii_digit(c) || c == '-' ? c : ' ';
    }
    out[i] = '\0';
}

static team_t team(const char *name)
{
    if (strcmp(name, "radiant") == 0 || strcmp(name, "goodguys") == 0) {
        return TEAM_RADIANT;
    }
    if (strcmp(name, "dire") == 0 || strcmp(name, "badguys") == 0) {
        return TEAM_DIRE;
    }
    return TEAM_UNKNOWN;
}

static match_phase_t phase(const char *name)
{
    name = without_prefix(name, "DOTA_GAMERULES_STATE_");
    if (strcmp(name, "GAME_IN_PROGRESS") == 0) {
        return MATCH_LIVE;
    }
    if (strcmp(name, "PRE_GAME") == 0) {
        return MATCH_PRE_GAME;
    }
    if (strcmp(name, "POST_GAME") == 0 || strcmp(name, "LAST") == 0) {
        return MATCH_FINISHED;
    }
    if (strcmp(name, "HERO_SELECTION") == 0 || strcmp(name, "STRATEGY_TIME") == 0 ||
        strcmp(name, "TEAM_SHOWCASE") == 0 || strcmp(name, "WAIT_FOR_PLAYERS_TO_LOAD") == 0 ||
        strcmp(name, "WAIT_FOR_MAP_TO_LOAD") == 0) {
        return MATCH_DRAFT;
    }
    return MATCH_IDLE;
}

static action_t action(const cJSON *node, const char *name, bool item)
{
    action_t result = {
        .level = number(node, "level", 0),
        .cooldown = number(node, "cooldown", 0),
        .charges = number(node, "charges", 0),
        .passive = flag(node, "passive") == 1,
        .ultimate = flag(node, "ultimate") == 1,
        .can_cast = flag(node, "can_cast"),
    };
    if (item && result.charges == GSI_UNKNOWN) {
        result.charges = number(node, "item_charges", 0);
    }
    if (item && result.charges == GSI_UNKNOWN) {
        result.charges = number(node, "ability_charges", 0);
    }
    display_name(result.name, item ? 7 : sizeof(result.name), name);
    return result;
}

static action_t read_item(const cJSON *items, const char *key)
{
    const cJSON *node = cJSON_GetObjectItemCaseSensitive(items, key);
    const char *id = string(node, "name");
    const char *name = without_prefix(id, "item_");
    if (!*name || strcmp(name, "empty") == 0) {
        return (action_t){0};
    }
    action_t result = action(node, name, true);
    result.icon = icon_id(id);
    return result;
}

static void read_actions(const cJSON *root, match_t *match, const char *hero_id)
{
    const cJSON *abilities = cJSON_GetObjectItemCaseSensitive(root, "abilities");
    const cJSON *items = cJSON_GetObjectItemCaseSensitive(root, "items");
    char hero_prefix[64];
    snprintf(hero_prefix, sizeof(hero_prefix), "%s_", hero_id);
    unsigned count = 0;
    for (unsigned i = 0; i < 32; ++i) {
        char key[12];
        snprintf(key, sizeof(key), "ability%u", i);
        const cJSON *node = cJSON_GetObjectItemCaseSensitive(abilities, key);
        const char *name = string(node, "name");
        if (!*name || strcmp(name, "empty") == 0 || strcmp(name, "generic_hidden") == 0 ||
            strcmp(name, "attribute_bonus") == 0 || strcmp(name, "plus_high_five") == 0 ||
            strncmp(name, "special_bonus_", 14) == 0) {
            continue;
        }
        action_t entry = action(node, without_prefix(name, hero_prefix), false);
        entry.icon = icon_id(name);
        if (count < GSI_ABILITY_SLOTS) {
            match->abilities[count++] = entry;
        } else if (entry.ultimate) {
            for (unsigned slot = GSI_ABILITY_SLOTS; slot > 0; --slot) {
                if (!match->abilities[slot - 1].ultimate) {
                    match->abilities[slot - 1] = entry;
                    break;
                }
            }
        }
    }
    for (unsigned i = 0; i < GSI_ITEM_SLOTS; ++i) {
        char key[12];
        snprintf(key, sizeof(key), "slot%u", i);
        match->items[i] = read_item(items, i == GSI_ITEM_SLOTS - 1 ? "neutral0" : key);
    }

    static const char *const owned_slots[GSI_OWNED_SLOTS] = {
        "slot0", "slot1", "slot2", "slot3", "slot4", "slot5", "slot6", "slot7", "slot8",
        "stash0", "stash1", "stash2", "stash3", "stash4", "stash5", "neutral0",
        [GSI_TELEPORT_SLOT] = "teleport0",
    };
    match->teleport = read_item(items, owned_slots[GSI_TELEPORT_SLOT]);
    for (unsigned i = 0; i < GSI_OWNED_SLOTS; ++i) {
        const char *name = string(cJSON_GetObjectItemCaseSensitive(items, owned_slots[i]), "name");
        if (*name) {
            match->inventory_mask |= UINT32_C(1) << i;
            if (strcmp(name, "empty") != 0 && strcmp(name, "item_empty") != 0) {
                match->inventory[i] = icon_id(name);
            }
        }
    }
}

static objective_state_t objective_state(const char *name)
{
    if (!strcmp(name, "alive")) return OBJECTIVE_STATE_ALIVE;
    if (!strcmp(name, "respawn_base") || !strcmp(name, "has_not_spawned") || !strcmp(name, "respawning"))
        return OBJECTIVE_STATE_COUNTDOWN;
    if (!strcmp(name, "respawn_variable")) return OBJECTIVE_STATE_WINDOW;
    if (!strcmp(name, "aegis_held")) return OBJECTIVE_STATE_AEGIS;
    return OBJECTIVE_STATE_UNKNOWN;
}

static void read_objectives(const cJSON *root, const cJSON *map, objective_feed_t *feed)
{
    const int mode = number(map, "game_mode", 0);
    const char *mode_name = string(map, "game_mode");
    const char *map_name = string(map, "name");
    feed->standard_schedule = !*string(map, "customgamename") &&
        (!*map_name || !strcmp(map_name, "start") || !strcmp(map_name, "dota")) &&
        mode != 23 && strcmp(mode_name, "23") && strcmp(mode_name, "turbo") &&
        strcmp(mode_name, "DOTA_GAMEMODE_TURBO");
    feed->game_time = number(map, "game_time", 0);
    feed->roshan = objective_state(string(map, "roshan_state"));
    feed->roshan_seconds = number(map, "roshan_state_end_seconds", 0);
    feed->tormentor = objective_state(string(map, "tormentor_state"));
    feed->tormentor_seconds = number(map, "tormentor_state_end_seconds", 0);
    const cJSON *event = NULL;
    const cJSON *events = cJSON_GetObjectItemCaseSensitive(root, "events");
    if (!cJSON_IsArray(events)) return;
    cJSON_ArrayForEach(event, events) {
        const char *type = string(event, "event_type");
        objective_event_kind_t kind = !strcmp(type, "roshan_killed") ? OBJECTIVE_ROSHAN_KILLED :
            !strcmp(type, "aegis_picked_up") ? OBJECTIVE_AEGIS_PICKED_UP :
            !strcmp(type, "aegis_denied") ? OBJECTIVE_AEGIS_DENIED :
            !strcmp(type, "tormentor_killed") ? OBJECTIVE_TORMENTOR_KILLED : OBJECTIVE_EVENT_NONE;
        const int time = number(event, "game_time", 0);
        if (!kind || time < 0) continue;
        if (feed->event_count == GSI_OBJECTIVE_EVENTS) break;
        feed->events[feed->event_count++] = (objective_event_t){time, kind};
    }
}

static match_t snapshot(const cJSON *root)
{
    const cJSON *map = cJSON_GetObjectItemCaseSensitive(root, "map");
    const cJSON *player = cJSON_GetObjectItemCaseSensitive(root, "player");
    const cJSON *hero = cJSON_GetObjectItemCaseSensitive(root, "hero");
    match_phase_t state = phase(string(map, "game_state"));
    if (state != MATCH_IDLE &&
        (strcmp(string(player, "activity"), "spectating") == 0 ||
         cJSON_IsObject(cJSON_GetObjectItemCaseSensitive(player, "team2")) ||
         cJSON_IsObject(cJSON_GetObjectItemCaseSensitive(player, "team3")))) {
        return (match_t){.phase = MATCH_SPECTATOR};
    }
    match_t result = {
        .phase = state,
        .match_id = match_id(map),
        .team = team(string(player, "team_name")),
        .winner = team(string(map, "win_team")),
        .paused = flag(map, "paused") == 1,
        .clock = number(map, "clock_time", -86400),
        .radiant_score = number(map, "radiant_score", 0),
        .dire_score = number(map, "dire_score", 0),
        .team_score = number(player, "team_score", 0),
        .level = number(hero, "level", 0),
        .health = number(hero, "health", 0),
        .max_health = number(hero, "max_health", 1),
        .mana = number(hero, "mana", 0),
        .max_mana = number(hero, "max_mana", 1),
        .alive = flag(hero, "alive"),
        .respawn = number(hero, "respawn_seconds", 0),
        .kills = number(player, "kills", 0),
        .deaths = number(player, "deaths", 0),
        .assists = number(player, "assists", 0),
        .last_hits = number(player, "last_hits", 0),
        .denies = number(player, "denies", 0),
        .gold = number(player, "gold", 0),
        .net_worth = net_worth(player, "net_worth"),
        .gpm = number(player, "gpm", 0),
        .xpm = number(player, "xpm", 0),
        .buyback_cost = number(hero, "buyback_cost", 1),
        .buyback_cooldown = number(hero, "buyback_cooldown", 0),
    };
    if (result.net_worth == GSI_UNKNOWN) {
        result.net_worth = net_worth(player, "net_worth_estimate");
        result.net_worth_estimated = result.net_worth != GSI_UNKNOWN;
    }
    const char *hero_id = without_prefix(string(hero, "name"), "npc_dota_hero_");
    result.hero_icon = icon_id(string(hero, "name"));
    display_name(result.hero, sizeof(result.hero), hero_id);
    read_actions(root, &result, hero_id);
    read_objectives(root, map, &result.objectives);
    return result;
}

gsi_result_t gsi_parse(const char *body, size_t length, const char *token, match_t *match)
{
    if (length == 0 || length > GSI_MAX_BODY || !gsi_json_shape_valid(body, length)) {
        return GSI_BAD_JSON;
    }
    // The receiver appends the required NUL to the supplied buffer.
    cJSON *root = cJSON_ParseWithLengthOpts(body, length + 1, NULL, true);
    if (!cJSON_IsObject(root)) {
        cJSON_Delete(root);
        return GSI_BAD_JSON;
    }
    const cJSON *auth = cJSON_GetObjectItemCaseSensitive(root, "auth");
    const char *supplied = string(auth, "token");
    gsi_result_t result = GSI_FORBIDDEN;
    if (gsi_valid_token(token) && strcmp(supplied, token) == 0) {
        *match = snapshot(root);
        result = GSI_OK;
    }
    cJSON_Delete(root);
    return result;
}

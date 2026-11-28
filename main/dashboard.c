#include "dashboard.h"

#include <stdio.h>
#include <string.h>
#include "esp_attr.h"
#include "icons.h"
#include "panel.h"
#include "sdkconfig.h"

#define RGB(r, g, b) ((((r) & 0xf8) << 8) | (((g) & 0xfc) << 3) | ((b) >> 3))

enum {
    BG = RGB(10, 15, 24), SURFACE = RGB(18, 26, 39), TILE = RGB(24, 35, 52),
    BORDER = RGB(37, 53, 74), WHITE = RGB(235, 241, 252), MUTED = RGB(150, 168, 194),
    GREEN = RGB(105, 223, 161), RED = RGB(246, 125, 133),
    BLUE = RGB(111, 184, 247), GOLD = RGB(248, 204, 118),
};

// 5 by 7, one row per byte. The dashboard only uses this ASCII subset.
static const uint8_t glyphs[][7] = {
    ['0'-32]={14,17,19,21,25,17,14}, ['1'-32]={4,12,4,4,4,4,14},
    ['2'-32]={14,17,1,2,4,8,31}, ['3'-32]={30,1,1,14,1,1,30},
    ['4'-32]={2,6,10,18,31,2,2}, ['5'-32]={31,16,16,30,1,1,30},
    ['6'-32]={14,16,16,30,17,17,14}, ['7'-32]={31,1,2,4,8,8,8},
    ['8'-32]={14,17,17,14,17,17,14}, ['9'-32]={14,17,17,15,1,1,14},
    ['A'-32]={14,17,17,31,17,17,17}, ['B'-32]={30,17,17,30,17,17,30},
    ['C'-32]={14,17,16,16,16,17,14}, ['D'-32]={30,17,17,17,17,17,30},
    ['E'-32]={31,16,16,30,16,16,31}, ['F'-32]={31,16,16,30,16,16,16},
    ['G'-32]={14,17,16,23,17,17,15}, ['H'-32]={17,17,17,31,17,17,17},
    ['I'-32]={14,4,4,4,4,4,14}, ['J'-32]={7,2,2,2,2,18,12},
    ['K'-32]={17,18,20,24,20,18,17}, ['L'-32]={16,16,16,16,16,16,31},
    ['M'-32]={17,27,21,21,17,17,17}, ['N'-32]={17,25,21,19,17,17,17},
    ['O'-32]={14,17,17,17,17,17,14}, ['P'-32]={30,17,17,30,16,16,16},
    ['Q'-32]={14,17,17,17,21,18,13}, ['R'-32]={30,17,17,30,20,18,17},
    ['S'-32]={15,16,16,14,1,1,30}, ['T'-32]={31,4,4,4,4,4,4},
    ['U'-32]={17,17,17,17,17,17,14}, ['V'-32]={17,17,17,17,17,10,4},
    ['W'-32]={17,17,17,21,21,21,10}, ['X'-32]={17,17,10,4,10,17,17},
    ['Y'-32]={17,17,10,4,4,4,4}, ['Z'-32]={31,1,2,4,8,16,31},
    ['-'-32]={0,0,0,31,0,0,0}, ['.'-32]={0,0,0,0,0,12,12},
    [':'-32]={0,12,12,0,12,12,0}, ['/'-32]={1,1,2,4,8,16,16},
    ['+'-32]={0,4,4,31,4,4,0}, ['?'-32]={14,17,1,2,4,0,4},
};

DMA_ATTR static uint16_t stripe[LCD_WIDTH * LCD_STRIPE_ROWS];

typedef struct { int top, bottom; } canvas_t;

static void rect(canvas_t c, int x, int y, int w, int h, uint16_t color)
{
    int left = x < 0 ? 0 : x;
    int right = x + w > LCD_WIDTH ? LCD_WIDTH : x + w;
    int top = y < c.top ? c.top : y;
    int bottom = y + h > c.bottom ? c.bottom : y + h;
    uint16_t wire = __builtin_bswap16(color);
    for (int row = top; row < bottom; ++row) {
        for (int col = left; col < right; ++col) {
            stripe[(row - c.top) * LCD_WIDTH + col] = wire;
        }
    }
}

static void label(canvas_t c, int x, int y, int scale, uint16_t color, const char *text)
{
    if (y >= c.bottom || y + 7 * scale <= c.top) {
        return;
    }
    for (; *text; ++text, x += 6 * scale) {
        unsigned char ch = *text;
        if (ch < ' ' || ch > 'Z') {
            ch = '?';
        }
        for (int row = 0; row < 7; ++row) {
            for (int col = 0; col < 5; ++col) {
                if (glyphs[ch - ' '][row] & (16 >> col)) {
                    rect(c, x + col * scale, y + row * scale, scale, scale, color);
                }
            }
        }
    }
}

static void centered(canvas_t c, int center, int y, int scale, uint16_t color, const char *text)
{
    label(c, center - ((int)strlen(text) * 6 - 1) * scale / 2, y, scale, color, text);
}

static void compact(char out[8], int value)
{
    if (value < 0 || value > 999999) {
        strcpy(out, "-");
    } else if (value >= 10000) {
        snprintf(out, 8, "%u.%uK", (unsigned)value / 1000, (unsigned)value / 100 % 10);
    } else {
        snprintf(out, 8, "%u", (unsigned)value);
    }
}

static void time_label(char out[16], int seconds)
{
    if (seconds == GSI_UNKNOWN) {
        strcpy(out, "--:--");
        return;
    }
    unsigned magnitude = seconds < 0 ? (unsigned)-seconds : (unsigned)seconds;
    snprintf(out, 16, "%s%02u:%02u", seconds < 0 ? "-" : "", magnitude / 60, magnitude % 60);
}

static void rounded(canvas_t c, int x, int y, int w, int h, uint16_t color)
{
    rect(c, x + 2, y, w - 4, 1, color);
    rect(c, x + 1, y + 1, w - 2, 1, color);
    rect(c, x, y + 2, w, h - 4, color);
    rect(c, x + 1, y + h - 2, w - 2, 1, color);
    rect(c, x + 2, y + h - 1, w - 4, 1, color);
}

static void sprite(canvas_t c, int x, int y, const icon_t *icon, bool dim)
{
    uint16_t palette[16];
    for (unsigned i = 0; i < 16; ++i) {
        uint16_t color = (uint16_t)icon->palette[i * 2] << 8 | icon->palette[i * 2 + 1];
        palette[i] = __builtin_bswap16(dim ? (color & 0xf7de) >> 1 : color);
    }
    int first = c.top > y ? c.top - y : 0;
    int last = c.bottom < y + icon->height ? c.bottom - y : icon->height;
    for (int row = first; row < last; ++row) {
        uint16_t *out = stripe + (y + row - c.top) * LCD_WIDTH + x;
        for (int col = 0; col < icon->width; ++col) {
            int at = row * icon->width + col;
            uint8_t packed = icon->pixels[at / 2];
            out[col] = palette[at % 2 ? packed & 15 : packed >> 4];
        }
    }
}

static void score(canvas_t c, int x, const char *name, int value, uint16_t accent, bool ours)
{
    rounded(c, x, 6, 88, 34, SURFACE);
    rect(c, x + 1, 11, 2, 24, accent);
    centered(c, x + 44, 10, 1, accent, name);
    char number[8];
    compact(number, value);
    centered(c, x + 44, 21, 2, WHITE, number);
    if (ours) {
        rect(c, x + 39, 37, 10, 1, accent);
    }
}

static void header(canvas_t c, const match_t *match)
{
    if (c.top >= 41) {
        return;
    }
    int radiant = match->radiant_score;
    int dire = match->dire_score;
    if (match->team == TEAM_RADIANT && radiant == GSI_UNKNOWN) {
        radiant = match->team_score;
    }
    if (match->team == TEAM_DIRE && dire == GSI_UNKNOWN) {
        dire = match->team_score;
    }
    score(c, 8, "RADIANT", radiant, GREEN, match->team == TEAM_RADIANT);
    score(c, 224, "DIRE", dire, RED, match->team == TEAM_DIRE);

    char clock[16];
    time_label(clock, match->clock);
    centered(c, 160, 6, strlen(clock) > 6 ? 2 : 3, WHITE, clock);
    const char *status = "LIVE MATCH";
    uint16_t color = BLUE;
    if (match->phase == MATCH_FINISHED) {
        status = match->winner == TEAM_RADIANT ? "RADIANT WINS" :
            match->winner == TEAM_DIRE ? "DIRE WINS" : "MATCH COMPLETE";
        color = GOLD;
    } else if (match->paused) {
        status = "PAUSED";
        color = GOLD;
    } else if (match->phase == MATCH_PRE_GAME) {
        status = "PRE GAME";
        color = MUTED;
    }
    centered(c, 160, 32, 1, color, status);
}

static void gauge(canvas_t c, int y, const char *title, int value, int maximum, uint16_t accent)
{
    char current[8], limit[8], value_text[20];
    compact(current, value);
    compact(limit, maximum);
    snprintf(value_text, sizeof(value_text), "%s / %s", current, limit);
    label(c, 87, y, 1, accent, title);
    label(c, 230 - (int)strlen(value_text) * 6, y, 1, WHITE, value_text);
    rect(c, 87, y + 10, 143, 4, BORDER);
    if (value >= 0 && maximum > 0) {
        int filled = value >= maximum ? 143 : 143 * value / maximum;
        rect(c, 87, y + 10, filled, 4, accent);
    }
}

static void buyback(canvas_t c, const match_t *match)
{
    rounded(c, 240, 52, 66, 55, TILE);
    char value[16];
    const char *status = "GOLD COST";
    uint16_t accent = GOLD;
    if (match->buyback_cooldown > 0) {
        time_label(value, match->buyback_cooldown);
        status = "COOLDOWN";
        accent = RED;
    } else {
        compact(value, match->buyback_cost);
        if (match->buyback_cooldown == 0 && match->buyback_cost > 0 && match->gold >= 0) {
            bool affordable = match->gold >= match->buyback_cost;
            status = affordable ? "FUNDED" : "LOW GOLD";
            accent = affordable ? GREEN : GOLD;
        }
    }
    centered(c, 273, 58, 1, MUTED, "BUYBACK");
    centered(c, 273, 72, strlen(value) <= 5 ? 2 : 1, accent, value);
    centered(c, 273, 94, 1, MUTED, status);
}

static void hero_panel(canvas_t c, const match_t *match)
{
    if (c.bottom <= 46 || c.top >= 113) {
        return;
    }
    rounded(c, 8, 46, 304, 67, SURFACE);
    rounded(c, 13, 51, 66, 50, BORDER);
    icon_t hero;
    char title[25];
    if (icon_find(match->hero_icon, &hero) && hero.width == 64 && hero.height == 48) {
        sprite(c, 14, 52, &hero, match->alive == 0);
        int length = hero.title_length < sizeof(title) ? hero.title_length : sizeof(title) - 1;
        snprintf(title, sizeof(title), "%.*s", length, hero.title);
    } else {
        centered(c, 46, 69, 2, MUTED, "?");
        title[0] = '\0';
    }
    const char *name = title[0] ? title : match->hero[0] ? match->hero : "HERO";
    label(c, 87, strlen(name) > 11 ? 58 : 54, strlen(name) > 11 ? 1 : 2, WHITE, name);
    char value[8], level[13];
    compact(value, match->level);
    snprintf(level, sizeof(level), "LVL %s", value);
    rounded(c, 18, 94, 56, 14, BG);
    centered(c, 46, 98, 1, GOLD, level);
    if (match->alive == 0) {
        char respawn[16];
        time_label(respawn, match->respawn);
        rounded(c, 17, 70, 58, 14, BG);
        centered(c, 46, 74, 1, RED, respawn);
    }
    gauge(c, 73, "HP", match->health, match->max_health, GREEN);
    gauge(c, 93, "MP", match->mana, match->max_mana, BLUE);
    buyback(c, match);
}

static void stat(canvas_t c, int x, int width, const char *title, const char *value, uint16_t color)
{
    rounded(c, x, 119, width, 30, SURFACE);
    int center = x + width / 2;
    centered(c, center, 123, 1, MUTED, title);
    centered(c, center, 133, (int)strlen(value) * 12 <= width - 4 ? 2 : 1, color, value);
}

static void stats(canvas_t c, const match_t *match)
{
    if (c.bottom <= 119 || c.top >= 149) {
        return;
    }
    char gold[8], net[8], gpm[8], xpm[8], kills[8], deaths[8], assists[8], lh[8], dn[8];
    compact(gold, match->gold);
    compact(net, match->net_worth);
    compact(gpm, match->gpm);
    compact(xpm, match->xpm);
    compact(kills, match->kills);
    compact(deaths, match->deaths);
    compact(assists, match->assists);
    compact(lh, match->last_hits);
    compact(dn, match->denies);
    char kda[24], farm[16];
    snprintf(kda, sizeof(kda), "%.3s/%.3s/%.3s", kills, deaths, assists);
    snprintf(farm, sizeof(farm), "%.4s/%.4s", lh, dn);
    stat(c, 8, 70, "K / D / A", kda, WHITE);
    stat(c, 81, 54, "LH / DN", farm, WHITE);
    stat(c, 138, 44, "GOLD", gold, GOLD);
    stat(c, 185, 45, "NET", net, GOLD);
    stat(c, 233, 38, "GPM", gpm, WHITE);
    stat(c, 274, 38, "XPM", xpm, WHITE);
}

static void action_row(canvas_t c, int y, const action_t *actions, int count, bool items)
{
    if (c.bottom <= y || c.top >= y + 39) {
        return;
    }
    rounded(c, 8, y, 304, 39, SURFACE);
    label(c, 14, y + 12, 1, WHITE, items ? "ITEMS" : "SKILLS");
    label(c, 14, y + 23, 1, MUTED, items ? "NEUTRAL" : "COOLDOWN");
    const int step = 246 / count;
    for (int i = 0; i < count; ++i) {
        int x = 63 + i * step;
        int center = x + step / 2;
        const action_t *action = actions + i;
        bool neutral = items && i == count - 1;
        uint16_t edge = action->ultimate ? GOLD : neutral ? BLUE : BORDER;
        rounded(c, x + 1, y + 2, step - 2, 34, edge);
        rounded(c, x + 2, y + 3, step - 4, 32, TILE);
        if (!action->name[0]) {
            centered(c, center, y + 15, 1, MUTED, neutral ? "N" : "-");
            continue;
        }

        bool cooldown = action->cooldown > 0;
        bool unlearned = action->level == 0;
        icon_t icon;
        if (icon_find(action->icon, &icon) && icon.width <= step - 1 && icon.height <= 30) {
            sprite(c, center - icon.width / 2, y + 19 - icon.height / 2, &icon,
                cooldown || unlearned || (action->can_cast == 0 && !action->passive));
        } else {
            char first[5], rest[5];
            snprintf(first, sizeof(first), "%.4s", action->name);
            snprintf(rest, sizeof(rest), "%.4s", action->name + (strlen(action->name) > 4 ? 4 : strlen(action->name)));
            centered(c, center, y + 9, 1, WHITE, first);
            if (rest[0]) {
                centered(c, center, y + 20, 1, WHITE, rest);
            }
        }

        if (cooldown || unlearned) {
            char status[16];
            if (unlearned) {
                strcpy(status, "LV 0");
            } else if (action->cooldown >= 60 && action->cooldown <= 599) {
                snprintf(status, sizeof(status), "%u:%02u", (unsigned)action->cooldown / 60,
                    (unsigned)action->cooldown % 60);
            } else {
                compact(status, action->cooldown);
            }
            rect(c, center - 16, y + 13, 32, 12, BG);
            centered(c, center, y + 16, 1, cooldown ? GOLD : MUTED, status);
        } else if (action->charges > 0) {
            char charges[8];
            snprintf(charges, sizeof(charges), "%u", (unsigned)(action->charges > 999 ? 999 : action->charges));
            int width = (int)strlen(charges) * 6 + 4;
            rect(c, x + step - width - 2, y + 23, width, 11, BG);
            centered(c, x + step - width / 2 - 2, y + 25, 1, WHITE, charges);
        }

        if (!cooldown && action->can_cast == 1 && !unlearned) {
            rect(c, center - 9, y + 35, 18, 1, GREEN);
        }
    }
}

static void waiting(canvas_t c, screen_t screen, const char *ip, match_phase_t phase)
{
    const char *message = "WAITING FOR GSI";
    const char *detail = "START DOTA 2 WITH GSI ENABLED";
    uint16_t accent = BLUE;
    if (screen == SCREEN_SETUP) {
        message = "SETUP REQUIRED";
        detail = "CHECK SETTINGS IN MENUCONFIG";
        accent = GOLD;
    } else if (screen == SCREEN_WIFI) {
        message = "CONNECTING WI-FI";
        detail = "ESP32-C3 / 2.4 GHZ";
    } else if (screen == SCREEN_STALE) {
        message = "GSI SIGNAL LOST";
        detail = "CHECK GAME AND CONNECTION";
        accent = RED;
    } else if (phase == MATCH_DRAFT) {
        message = "HERO SELECTION";
        detail = "WAITING FOR THE MATCH TO START";
    } else if (phase == MATCH_SPECTATOR) {
        message = "SPECTATOR MODE";
        detail = "JOIN AS A PLAYER TO SEE STATS";
    }

    label(c, 14, 17, 1, MUTED, "GSI TRACKER");
    rect(c, 14, 29, 292, 1, BORDER);
    rounded(c, 14, 43, 292, 116, SURFACE);
    rect(c, 15, 52, 2, 97, accent);
    centered(c, 160, 60, 3, WHITE, "DOTA 2");
    centered(c, 160, 106, 2, accent, message);
    centered(c, 160, 134, 1, MUTED, detail);
    rounded(c, 14, 170, 292, 52, SURFACE);
    if (*ip) {
        label(c, 25, 179, 1, GREEN, "WI-FI CONNECTED");
        label(c, 25, 195, 2, WHITE, ip);
        label(c, 252, 196, 1, MUTED, "8080");
    } else {
        label(c, 25, 180, 1, MUTED, "WI-FI IP NOT AVAILABLE");
#ifdef CONFIG_TRACKER_HAS_USB
        label(c, 25, 197, 1, WHITE, "USB / LOCAL GSI BRIDGE");
#endif
    }
}

esp_err_t dashboard_draw(screen_t screen, const char *ip, const match_t *match)
{
    for (int y = 0; y < LCD_HEIGHT; y += LCD_STRIPE_ROWS) {
        canvas_t canvas = {y, y + LCD_STRIPE_ROWS};
        rect(canvas, 0, y, LCD_WIDTH, LCD_STRIPE_ROWS, BG);
        if (screen == SCREEN_MATCH &&
            (match->phase == MATCH_PRE_GAME || match->phase == MATCH_LIVE ||
             match->phase == MATCH_FINISHED)) {
            header(canvas, match);
            hero_panel(canvas, match);
            stats(canvas, match);
            action_row(canvas, 155, match->abilities, GSI_ABILITY_SLOTS, false);
            action_row(canvas, 198, match->items, GSI_ITEM_SLOTS, true);
        } else {
            waiting(canvas, screen, ip, match->phase);
        }
        esp_err_t error = panel_write(y, LCD_STRIPE_ROWS, stripe);
        if (error != ESP_OK) {
            return error;
        }
    }
    return ESP_OK;
}

#include "dashboard.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "esp_attr.h"
#include "esp_rom_crc.h"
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
    ['%'-32]={24,25,2,4,8,19,3},
};

DMA_ATTR static uint16_t stripe[LCD_WIDTH * LCD_STRIPE_ROWS];

enum { TILE_WIDTH = 32, TILE_COLUMNS = LCD_WIDTH / TILE_WIDTH };
_Static_assert(LCD_WIDTH % TILE_WIDTH == 0 && LCD_HEIGHT % LCD_STRIPE_ROWS == 0,
    "The comparison grid must cover the display exactly");
static uint32_t shown[LCD_HEIGHT / LCD_STRIPE_ROWS][TILE_COLUMNS];
static bool have_frame;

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

static uint16_t notice_text(const match_notice_t *notice, char text[24])
{
    switch (notice->kind) {
    case NOTICE_LOW_HP:
        snprintf(text, 24, "LOW HP %d%%", notice->value);
        return RED;
    case NOTICE_DEATH:
        snprintf(text, 24, "+%d DEATH", notice->value);
        return RED;
    case NOTICE_KILL:
        snprintf(text, 24, "+%d KILL", notice->value);
        return GREEN;
    case NOTICE_LEVEL:
        snprintf(text, 24, "LEVEL %d", notice->value);
        return GOLD;
    case NOTICE_ASSIST:
        snprintf(text, 24, "+%d ASSIST", notice->value);
        return BLUE;
    case NOTICE_ITEM:
        if (notice->value > 1) {
            snprintf(text, 24, "NEW ITEMS +%d", notice->value);
        } else if (notice->item[0]) {
            snprintf(text, 24, "NEW %.8s", notice->item);
        } else {
            strcpy(text, "NEW ITEM");
        }
        return GOLD;
    default:
        return MUTED;
    }
}

static void header(canvas_t c, const match_t *match, const match_notice_t *notice)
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
    char event[24];
    if (match->phase == MATCH_LIVE && !match->paused && notice && notice->kind != NOTICE_NONE) {
        color = notice_text(notice, event);
        status = event;
        rounded(c, 98, 29, 124, 12, TILE);
        rect(c, 100, 31, 2, 8, color);
    }
    centered(c, 160, 32, 1, color, status);
}

static uint16_t mix_color(uint16_t from, uint16_t to, unsigned amount)
{
    unsigned red = (((from >> 11) & 31) * (255 - amount) + ((to >> 11) & 31) * amount) / 255;
    unsigned green = (((from >> 5) & 63) * (255 - amount) + ((to >> 5) & 63) * amount) / 255;
    unsigned blue = ((from & 31) * (255 - amount) + (to & 31) * amount) / 255;
    return (uint16_t)(red << 11 | green << 5 | blue);
}

static void gauge(canvas_t c, int y, const char *title, int value, int maximum, uint16_t accent,
    uint16_t number_color)
{
    char current[8], limit[8], value_text[20];
    compact(current, value);
    compact(limit, maximum);
    snprintf(value_text, sizeof(value_text), "%s / %s", current, limit);
    label(c, 87, y, 1, accent, title);
    label(c, 230 - (int)strlen(value_text) * 6, y, 1, number_color, value_text);
    rect(c, 87, y + 10, 143, 4, BORDER);
    if (value >= 0 && maximum > 0) {
        int filled = value >= maximum ? 143 : 143 * value / maximum;
        rect(c, 87, y + 10, filled, 4, accent);
    }
}

static void buyback(canvas_t c, const match_t *match)
{
    rounded(c, 240, 52, 66, 55, TILE);
    char price[12] = "-";
    if (match->buyback_cost > 0) {
        snprintf(price, sizeof(price), "%d", match->buyback_cost);
    }
    char cooldown[20] = "CD ";
    char reserve[18];
    const char *status = "GOLD COST";
    uint16_t accent = GOLD;
    if (match->buyback_cost > 0 && match->gold >= 0) {
        int balance = match->gold - match->buyback_cost;
        if (balance >= 0) {
            snprintf(reserve, sizeof(reserve), "RES +%d", balance);
        } else {
            snprintf(reserve, sizeof(reserve), "NEED %d", -balance);
        }
        status = reserve;
        accent = balance >= 0 ? GREEN : GOLD;
    }
    bool on_cooldown = match->buyback_cooldown > 0;
    centered(c, 273, 58, 1, MUTED, "BUYBACK");
    centered(c, 273, 70, strlen(price) <= 5 ? 2 : 1, accent, price);
    centered(c, 273, on_cooldown ? 87 : 94, 1, MUTED, status);
    if (on_cooldown) {
        time_label(cooldown + 3, match->buyback_cooldown);
        centered(c, 273, 98, 1, RED, cooldown);
    }
}

static void hero_panel(canvas_t c, const match_t *match, uint8_t hp_glow)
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
    gauge(c, 73, "HP", match->health, match->max_health, mix_color(GREEN, RED, hp_glow),
        mix_color(WHITE, RED, hp_glow));
    gauge(c, 93, "MP", match->mana, match->max_mana, BLUE, WHITE);
    buyback(c, match);
}

static void stat(canvas_t c, int x, int y, int width, const char *title, const char *value,
    uint16_t color)
{
    rounded(c, x, y, width, 30, SURFACE);
    int center = x + width / 2;
    centered(c, center, y + 4, 1, MUTED, title);
    centered(c, center, y + 14, (int)strlen(value) * 12 <= width - 4 ? 2 : 1, color, value);
}

static void line(canvas_t c, int x, int y, int end_x, int end_y, uint16_t color)
{
    int dx = end_x - x, dy = -abs(end_y - y);
    int step_y = end_y > y ? 1 : -1;
    int error = dx + dy;
    for (;;) {
        rect(c, x, y, 1, 1, color);
        if (x == end_x && y == end_y) {
            break;
        }
        int twice = error * 2;
        if (twice >= dy) {
            error += dy;
            ++x;
        }
        if (twice <= dx) {
            error += dx;
            y += step_y;
        }
    }
}

static void farm_chart(canvas_t c, int x, int y, int width, int height,
    const farm_minute_t *farm)
{
    if (!farm || c.bottom <= y || c.top >= y + height) {
        return;
    }
    int max_hits = 1, low_gpm = 1000000, high_gpm = 0;
    for (int i = 0; i < FARM_MINUTES; ++i) {
        if (farm[i].last_hits > max_hits) {
            max_hits = farm[i].last_hits;
        }
        if (farm[i].gpm != GSI_UNKNOWN) {
            if (farm[i].gpm < low_gpm) {
                low_gpm = farm[i].gpm;
            }
            if (farm[i].gpm > high_gpm) {
                high_gpm = farm[i].gpm;
            }
        }
    }
    rect(c, x, y + height - 1, width, 1, BORDER);
    rect(c, x, y + height / 2, width, 1, BORDER);
    int step = width / FARM_MINUTES;
    for (int i = 0; i < FARM_MINUTES; ++i) {
        if (farm[i].last_hits != GSI_UNKNOWN) {
            int filled = 1 + (height - 3) * farm[i].last_hits / max_hits;
            rect(c, x + i * step + 2, y + height - 1 - filled, step - 4, filled,
                i == FARM_MINUTES - 1 ? BLUE : RGB(61, 121, 178));
        }
    }
    int previous_x = -1, previous_y = 0;
    for (int i = 0; i < FARM_MINUTES; ++i) {
        if (farm[i].gpm == GSI_UNKNOWN) {
            previous_x = -1;
            continue;
        }
        int px = x + i * step + step / 2;
        int py = y + (high_gpm == low_gpm ? height / 2 :
            2 + (height - 5) * (high_gpm - farm[i].gpm) / (high_gpm - low_gpm));
        if (previous_x >= 0) {
            line(c, previous_x, previous_y, px, py, GOLD);
        }
        rect(c, px - 1, py - 1, 3, 3, GOLD);
        previous_x = px;
        previous_y = py;
    }
}

static void stats(canvas_t c, const match_t *match, const farm_minute_t *farm)
{
    if (c.bottom <= 115 || c.top >= 145) {
        return;
    }
    char gold[8], net[8], gpm[12], xpm[12], kills[8], deaths[8], assists[8], lh[8], dn[8];
    compact(gold, match->gold);
    compact(net, match->net_worth);
    compact(gpm, match->gpm);
    compact(xpm, match->xpm);
    compact(kills, match->kills);
    compact(deaths, match->deaths);
    compact(assists, match->assists);
    compact(lh, match->last_hits);
    compact(dn, match->denies);
    char kda[24], lh_dn[16], pace[16];
    snprintf(kda, sizeof(kda), "%.3s/%.3s/%.3s", kills, deaths, assists);
    snprintf(lh_dn, sizeof(lh_dn), "%.4s/%.4s", lh, dn);
    if (match->gpm >= 10000) {
        snprintf(gpm, sizeof(gpm), "%uK", (unsigned)match->gpm / 1000);
    }
    if (match->xpm >= 10000) {
        snprintf(xpm, sizeof(xpm), "%uK", (unsigned)match->xpm / 1000);
    }
    snprintf(pace, sizeof(pace), "GPM%.4s XPM%.4s", gpm, xpm);
    stat(c, 8, 115, 65, "K / D / A", kda, WHITE);
    stat(c, 76, 115, 42, "GOLD", gold, GOLD);
    stat(c, 121, 115, 44, "NET", net, GOLD);
    rounded(c, 168, 115, 144, 30, SURFACE);
    label(c, 174, 118, 1, BLUE, "LH/DN");
    label(c, 208, 118, 1, WHITE, lh_dn);
    label(c, 174, 134, 1, GOLD, pace);
    farm_chart(c, 264, 119, 43, 22, farm);
}

static void death_panel(canvas_t c, const match_t *match)
{
    if (c.bottom <= 46 || c.top >= 145) {
        return;
    }
    rounded(c, 8, 46, 184, 99, SURFACE);
    rect(c, 9, 52, 2, 87, RED);
    centered(c, 100, 54, 1, MUTED, "RESPAWN IN");
    char seconds[12] = "--";
    if (match->respawn >= 0) {
        snprintf(seconds, sizeof(seconds), "%d", match->respawn);
    }
    centered(c, 100, 72, strlen(seconds) > 4 ? 4 : 6, WHITE, seconds);
    centered(c, 100, 129, 1, MUTED, "SECONDS");

    rounded(c, 196, 46, 116, 99, SURFACE);
    centered(c, 254, 55, 1, MUTED, "BUYBACK");
    char price[12] = "-";
    if (match->buyback_cost > 0) {
        snprintf(price, sizeof(price), "%d", match->buyback_cost);
    }
    centered(c, 254, 70, 3, GOLD, price);
    const char *status = "GOLD COST";
    char shortfall[24];
    bool known = match->buyback_cost > 0 && match->gold >= 0;
    bool affordable = known && match->gold >= match->buyback_cost;
    if (known && !affordable) {
        snprintf(shortfall, sizeof(shortfall), "NEED %d GOLD", match->buyback_cost - match->gold);
        status = shortfall;
    } else if (affordable) {
        status = match->buyback_cooldown == 0 ? "READY" : "FUNDED";
    }
    centered(c, 254, 105, 1, affordable ? GREEN : MUTED, status);
    if (match->buyback_cooldown > 0) {
        char cooldown[20] = "CD ";
        time_label(cooldown + 3, match->buyback_cooldown);
        centered(c, 254, 126, 1, RED, cooldown);
    }
}

static void summary(canvas_t c, const match_t *match, const match_signals_t *signals)
{
    header(c, match, NULL);
    rounded(c, 8, 46, 304, 64, SURFACE);
    bool known = match->team != TEAM_UNKNOWN && match->winner != TEAM_UNKNOWN;
    bool win = known && match->team == match->winner;
    centered(c, 160, 59, known ? 4 : 3, !known ? WHITE : win ? GREEN : RED,
        !known ? "MATCH COMPLETE" : win ? "VICTORY" : "DEFEAT");
    centered(c, 160, 96, 1, MUTED, "FINAL STATS");
    if (c.bottom > 119 && c.top < 149) {
        char kills[8], deaths[8], assists[8], kda[24], gpm[8], net[8];
        compact(kills, match->kills);
        compact(deaths, match->deaths);
        compact(assists, match->assists);
        snprintf(kda, sizeof(kda), "%.4s/%.4s/%.4s", kills, deaths, assists);
        compact(gpm, match->gpm);
        compact(net, match->net_worth);
        stat(c, 8, 119, 101, "K / D / A", kda, WHITE);
        stat(c, 113, 119, 95, "GPM", gpm, GOLD);
        stat(c, 212, 119, 100, "NET WORTH", net, GOLD);
    }
    rounded(c, 8, 155, 304, 81, SURFACE);
    label(c, 15, 166, 1, WHITE, "LAST 5 MIN");
    if (signals && signals->best_last_hits >= 0) {
        char record[20];
        snprintf(record, sizeof(record), "BEST LH %d", signals->best_last_hits);
        label(c, 15, 183, 1, BLUE, record);
        snprintf(record, sizeof(record), "AT %d MIN", signals->best_minute);
        label(c, 15, 196, 1, MUTED, record);
    } else {
        label(c, 15, 183, 1, BLUE, "BEST LH -");
    }
    char peak_value[8], peak[18];
    compact(peak_value, signals ? signals->peak_gpm : GSI_UNKNOWN);
    snprintf(peak, sizeof(peak), "PEAK %s GPM", peak_value);
    label(c, 15, 213, 1, GOLD, peak);
    farm_chart(c, 109, 169, 193, 55, signals ? signals->farm : NULL);
}

static void skill_levels(canvas_t c, int center, int y, const action_t *action)
{
    int level = action->level;
    if (level <= 0) {
        return;
    }
    uint16_t color = action->ultimate ? GOLD : BLUE;
    if (level > 8) {
        char value[8];
        compact(value, level);
        centered(c, center, y - 2, 1, color, value);
        return;
    }
    const int side = level <= 6 ? 4 : 3;
    const int gap = level <= 6 ? 2 : 1;
    int x = center - (level * (side + gap) - gap) / 2;
    for (int i = 0; i < level; ++i, x += side + gap) {
        rect(c, x, y, side, side, color);
    }
}

static void action_row(canvas_t c, int y, const action_t *actions, int count, bool items,
    const uint8_t *glow, const int *item_clock)
{
    if (c.bottom <= y || c.top >= y + 39) {
        return;
    }
    rounded(c, 8, y, 304, 39, SURFACE);
    label(c, 14, y + 12, 1, WHITE, items ? "ITEMS" : "SKILLS");
    label(c, 14, y + 23, 1, MUTED, items ? "NEUTRAL" : "COOLDOWN");
    const int step = 246 / count;
    const int frame_height = items ? 29 : 32;
    for (int i = 0; i < count; ++i) {
        int x = 63 + i * step;
        int center = x + step / 2;
        const action_t *action = actions + i;
        bool neutral = items && i == count - 1;
        bool cooldown = action->cooldown > 0;
        bool unlearned = action->level == 0;
        // can_cast can drop during another spell's cast animation. The
        // ability frame represents this slot's own cooldown and level.
        bool skill_ready = !items && action->level > 0 && !action->passive && action->cooldown == 0;
        uint16_t edge = action->ultimate ? GOLD : neutral ? BLUE : skill_ready ? GREEN : BORDER;
        if (glow && glow[i]) {
            edge = mix_color(items ? GREEN : edge, WHITE, glow[i]);
        }
        rounded(c, x + 1, y + 2, step - 2, frame_height, edge);
        rounded(c, x + 2, y + 3, step - 4, frame_height - 2, TILE);
        if (!action->name[0]) {
            centered(c, center, y + 15, 1, MUTED, neutral ? "N" : "-");
            continue;
        }

        icon_t icon;
        if (icon_find(action->icon, &icon) && icon.width <= step - 1 && icon.height <= 30) {
            sprite(c, center - icon.width / 2, y + (items ? 16 : 18) - icon.height / 2, &icon,
                cooldown || unlearned);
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
            } else {
                snprintf(status, sizeof(status), "%uS", (unsigned)action->cooldown);
            }
            rect(c, center - 16, y + 13, 32, 12, BG);
            centered(c, center, y + 16, 1, cooldown ? GOLD : MUTED, status);
        } else if (action->charges > 0) {
            char charges[8];
            snprintf(charges, sizeof(charges), "%u", (unsigned)(action->charges > 999 ? 999 : action->charges));
            int width = (int)strlen(charges) * 6 + 4;
            int badge_y = y + (items ? 19 : 22);
            rect(c, x + step - width - 2, badge_y, width, 11, BG);
            centered(c, x + step - width / 2 - 2, badge_y + 2, 1, WHITE, charges);
        }

        if (items && !cooldown && !unlearned && action->can_cast == 1) {
            rect(c, center - 9, y + 30, 18, 1, GREEN);
        } else if (!items) {
            skill_levels(c, center, y + 35, action);
        }
        if (items && !neutral && item_clock && item_clock[i] != GSI_UNKNOWN) {
            char time[16];
            time_label(time, item_clock[i]);
            centered(c, center, y + 32, 1, MUTED, time);
        }
    }
}

static int next_cooldown(int current, int seconds)
{
    return seconds > 0 && (!current || seconds < current) ? seconds : current;
}

static void important_cooldowns(canvas_t c, const match_t *match)
{
    if (c.bottom <= 228) {
        return;
    }
    int ultimate = 0, bkb = 0, blink = 0;
    for (int i = 0; i < GSI_ABILITY_SLOTS; ++i) {
        const action_t *ability = &match->abilities[i];
        if (ability->ultimate && ability->level != 0) {
            ultimate = next_cooldown(ultimate, ability->cooldown);
        }
    }
    for (int i = 0; i < GSI_ITEM_SLOTS - 1; ++i) {
        const action_t *item = &match->items[i];
        if (item->icon == icon_id("item_black_king_bar")) {
            bkb = next_cooldown(bkb, item->cooldown);
        } else if (match_item_is_blink(item->icon)) {
            blink = next_cooldown(blink, item->cooldown);
        }
    }
    if (!ultimate && !bkb && !blink) {
        return;
    }
    rect(c, 12, 228, 296, 1, BORDER);
    const int seconds[] = {ultimate, bkb, blink};
    const char *const names[] = {"ULT", "BKB", "BLINK"};
    const uint16_t colors[] = {GOLD, GOLD, BLUE};
    const int count = !!ultimate + !!bkb + !!blink;
    const int width = 296 / count;
    int x = 12;
    for (int i = 0; i < 3; ++i) {
        if (seconds[i]) {
            char text[24];
            snprintf(text, sizeof(text), "%s %dS", names[i], seconds[i]);
            centered(c, x + width / 2, 232, 1, colors[i], text);
            x += width;
        }
    }
}

static void waiting(canvas_t c, screen_t screen, const dashboard_link_t *link, match_phase_t phase)
{
    const char *message = "WAITING FOR GSI";
    const char *detail = "OPEN GSISTAT TRACKER ON PC";
    uint16_t accent = BLUE;
    if (screen == SCREEN_BOOT) {
        message = "STARTING";
        detail = "INITIALIZING CONNECTIONS";
    } else if (screen == SCREEN_SETUP) {
        message = "WI-FI SETUP";
        detail = "JOIN THIS NETWORK IN WINDOWS";
        accent = GOLD;
    } else if (screen == SCREEN_WIFI) {
        message = "CONNECTING WI-FI";
        detail = "CHECK ROUTER OR CONNECT USB";
    } else if (screen == SCREEN_STALE) {
        message = "GSI SIGNAL LOST";
        detail = link->source == GSI_SOURCE_USB && !link->usb ? "USB DISCONNECTED" :
            link->source == GSI_SOURCE_WIFI && !link->ip[0] ? "WI-FI DISCONNECTED" :
            "CHECK DOTA 2 AND THE PC APP";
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
    if (screen == SCREEN_SETUP) {
        label(c, 25, 178, 1, GOLD, link->ap_name);
        label(c, 25, 191, 1, WHITE, link->ap_key);
        label(c, 25, 205, 1, MUTED, "SETUP ADDRESS 192.168.4.1");
    } else if (*link->ip) {
        label(c, 25, 179, 1, GREEN, "WI-FI CONNECTED");
        label(c, 25, 195, 2, WHITE, link->ip);
        label(c, 252, 196, 1, MUTED, "8080");
    } else {
        label(c, 25, 180, 1, MUTED, "WI-FI IP NOT AVAILABLE");
#ifdef CONFIG_TRACKER_HAS_USB
        label(c, 25, 195, 1, WHITE, link->usb ? "USB CONNECTED" : "USB DISCONNECTED");
#endif
    }
    if (screen != SCREEN_SETUP && link->packet_age >= 0) {
        char age[32];
        const char *origin = link->source == GSI_SOURCE_USB ? "USB" : "WI-FI";
        snprintf(age, sizeof(age), "%s GSI %dS AGO", origin, link->packet_age);
        label(c, 25, 223, 1, MUTED, age);
    }
}

static esp_err_t present_stripe(int y)
{
    uint32_t sums[TILE_COLUMNS];
    uint32_t *previous = shown[y / LCD_STRIPE_ROWS];
    int first = TILE_COLUMNS;
    int end = 0;
    for (int tile = 0; tile < TILE_COLUMNS; ++tile) {
        uint32_t sum = 0;
        for (int row = 0; row < LCD_STRIPE_ROWS; ++row) {
            const uint16_t *pixels = stripe + row * LCD_WIDTH + tile * TILE_WIDTH;
            sum = esp_rom_crc32_le(sum, (const uint8_t *)pixels, TILE_WIDTH * sizeof(*pixels));
        }
        sums[tile] = sum;
        if (!have_frame || sum != previous[tile]) {
            if (tile < first) {
                first = tile;
            }
            end = tile + 1;
        }
    }
    if (!end) {
        return ESP_OK;
    }

    int x = first * TILE_WIDTH;
    int width = (end - first) * TILE_WIDTH;
    if (width < LCD_WIDTH) {
        // Compact rows from front to back after the comparisons. The output
        // of a row always ends before the source of the next row.
        for (int row = 0; row < LCD_STRIPE_ROWS; ++row) {
            memmove(stripe + row * width, stripe + row * LCD_WIDTH + x, width * sizeof(*stripe));
        }
    }
    esp_err_t error = panel_write(x, y, width, LCD_STRIPE_ROWS, stripe);
    if (error == ESP_OK) {
        memcpy(previous, sums, sizeof(sums));
    }
    return error;
}

esp_err_t dashboard_draw(screen_t screen, const dashboard_link_t *link, const match_t *match,
    const match_signals_t *signals)
{
    for (int y = 0; y < LCD_HEIGHT; y += LCD_STRIPE_ROWS) {
        canvas_t canvas = {y, y + LCD_STRIPE_ROWS};
        rect(canvas, 0, y, LCD_WIDTH, LCD_STRIPE_ROWS, screen == SCREEN_BLANK ? 0 : BG);
        if (screen == SCREEN_MATCH && match->phase == MATCH_FINISHED) {
            summary(canvas, match, signals);
        } else if (screen == SCREEN_MATCH &&
            (match->phase == MATCH_PRE_GAME || match->phase == MATCH_LIVE)) {
            header(canvas, match, signals ? &signals->notice : NULL);
            if (match->phase == MATCH_LIVE && match->alive == 0) {
                death_panel(canvas, match);
            } else {
                hero_panel(canvas, match, signals ? signals->hp_glow : 0);
                stats(canvas, match, signals ? signals->farm : NULL);
            }
            action_row(canvas, 147, match->abilities, GSI_ABILITY_SLOTS, false,
                signals ? signals->ability_glow : NULL, NULL);
            action_row(canvas, 188, match->items, GSI_ITEM_SLOTS, true,
                signals ? signals->item_glow : NULL, signals ? signals->item_clock : NULL);
            important_cooldowns(canvas, match);
        } else if (screen != SCREEN_BLANK) {
            waiting(canvas, screen, link, match->phase);
        }
        esp_err_t error = present_stripe(y);
        if (error != ESP_OK) {
            have_frame = false;
            return error;
        }
    }
    have_frame = true;
    return ESP_OK;
}

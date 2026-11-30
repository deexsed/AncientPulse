#include "dashboard.h"

#include "display_glyphs.h"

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
    if (y >= c.bottom || y + DISPLAY_GLYPH_HEIGHT * scale <= c.top) {
        return;
    }
    for (; *text; ++text, x += DISPLAY_GLYPH_ADVANCE * scale) {
        const uint8_t *glyph = display_glyph(*text);
        for (int row = 0; row < DISPLAY_GLYPH_HEIGHT; ++row) {
            for (int col = 0; col < DISPLAY_GLYPH_WIDTH; ++col) {
                if (glyph[row] & (16 >> col)) {
                    rect(c, x + col * scale, y + row * scale, scale, scale, color);
                }
            }
        }
    }
}

static void centered(canvas_t c, int center, int y, int scale, uint16_t color, const char *text)
{
    label(c, center - ((int)strlen(text) * DISPLAY_GLYPH_ADVANCE - 1) * scale / 2, y, scale, color, text);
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

static void compact_net(char out[10], const match_t *match)
{
    char value[8];
    const int gold = match->net_worth;
    if (gold >= 1000000) {
        snprintf(value, sizeof(value), "%u.%uM", (unsigned)gold / 1000000, (unsigned)gold / 100000 % 10);
    } else {
        compact(value, gold);
    }
    snprintf(out, 10, "%s%s", match->net_worth_estimated && gold >= 0 ? "~" : "", value);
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

static void sprite(canvas_t c, int x, int y, const icon_t *icon, bool dim, bool clip_corners)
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
        int inset = 0;
        if (clip_corners) {
            int from_bottom = icon->height - 1 - row;
            int from_edge = row < from_bottom ? row : from_bottom;
            if (from_edge < 2) {
                inset = 2 - from_edge;
            }
        }
        for (int col = inset; col < icon->width - inset; ++col) {
            int at = row * icon->width + col;
            uint8_t packed = icon->pixels[at / 2];
            out[col] = palette[at % 2 ? packed & 15 : packed >> 4];
        }
    }
}

static uint16_t notice_text(const match_notice_t *notice, char text[24])
{
    switch (notice->kind) {
    case NOTICE_DEATH:
        snprintf(text, 24, "+%d DEATH%s", notice->value, notice->value == 1 ? "" : "S");
        return RED;
    case NOTICE_KILL:
        snprintf(text, 24, "+%d KILL%s", notice->value, notice->value == 1 ? "" : "S");
        return GREEN;
    case NOTICE_LEVEL:
        snprintf(text, 24, "LEVEL %d", notice->value);
        return GOLD;
    case NOTICE_ASSIST:
        snprintf(text, 24, "+%d ASSIST%s", notice->value, notice->value == 1 ? "" : "S");
        return BLUE;
    case NOTICE_ITEM:
        if (notice->value > 1) {
            snprintf(text, 24, "NEW ITEMS +%d", notice->value);
        } else {
            strcpy(text, "NEW ITEM");
        }
        return GOLD;
    default:
        return MUTED;
    }
}

static int fitted_scale(const char *value, int width, int maximum)
{
    int scale = width / ((int)strlen(value) * DISPLAY_GLYPH_ADVANCE - 1);
    return scale < 1 ? 1 : scale > maximum ? maximum : scale;
}

static void header_value(canvas_t c, int center, int width, const char *title,
    const char *value, uint16_t color)
{
    int scale = fitted_scale(value, width, 2);
    centered(c, center, 4, 1, MUTED, title);
    centered(c, center, 14 + (14 - DISPLAY_GLYPH_HEIGHT * scale) / 2, scale, color, value);
}

static void count_label(char out[8], int value)
{
    if (value < 0) strcpy(out, "-");
    else if (value > 999) strcpy(out, "999+");
    else snprintf(out, 8, "%u", (unsigned)value);
}

static void match_clock(char out[16], int seconds)
{
    if (seconds >= 3600) {
        unsigned value = (unsigned)seconds;
        snprintf(out, 16, "%u:%02u:%02u", value / 3600, value / 60 % 60, value % 60);
    } else {
        time_label(out, seconds);
    }
}

static int team_score(const match_t *match, team_t team)
{
    int score = team == TEAM_RADIANT ? match->radiant_score : match->dire_score;
    return match->team == team && score == GSI_UNKNOWN ? match->team_score : score;
}

static void match_kda(char out[27], const match_t *match)
{
    char k[8], d[8], a[8];
    count_label(k, match->kills);
    count_label(d, match->deaths);
    count_label(a, match->assists);
    snprintf(out, 27, "%s/%s/%s", k, d, a);
    if (strlen(out) > 11) snprintf(out, 27, "%s/%s/%s",
        match->kills > 99 ? "99+" : k, match->deaths > 99 ? "99+" : d,
        match->assists > 99 ? "99+" : a);
}

static void match_header(canvas_t c, const match_t *match, team_t lead_flash)
{
    if (c.top >= 30) return;
    char number[12];
    if (lead_flash == TEAM_RADIANT) {
        rounded(c, 7, 2, 36, 26, TILE);
        rect(c, 8, 6, 1, 18, GREEN);
    } else if (lead_flash == TEAM_DIRE) {
        rounded(c, 277, 2, 36, 26, TILE);
        rect(c, 311, 6, 1, 18, RED);
    }
    count_label(number, team_score(match, TEAM_RADIANT));
    header_value(c, 25, 34, "RAD", number, GREEN);
    count_label(number, team_score(match, TEAM_DIRE));
    header_value(c, 295, 34, "DIRE", number, RED);
    char kda[27];
    match_kda(kda, match);
    header_value(c, 76, 65, "K/D/A", kda, WHITE);
    if (match->gold >= 0) snprintf(number, sizeof(number), "%u", (unsigned)match->gold);
    else strcpy(number, "-");
    header_value(c, 246, 62, "GOLD", number, GOLD);

    char clock[16];
    match_clock(clock, match->clock);
    int scale = fitted_scale(clock, 96, 3);
    centered(c, 160, 4 + (21 - DISPLAY_GLYPH_HEIGHT * scale) / 2, scale, WHITE, clock);
    rect(c, 110, 5, 1, 21, BORDER);
    rect(c, 210, 5, 1, 21, BORDER);
    rect(c, 8, 29, 304, 1, BORDER);
}

static uint16_t mix_color(uint16_t from, uint16_t to, unsigned amount)
{
    unsigned red = (((from >> 11) & 31) * (255 - amount) + ((to >> 11) & 31) * amount) / 255;
    unsigned green = (((from >> 5) & 63) * (255 - amount) + ((to >> 5) & 63) * amount) / 255;
    unsigned blue = ((from & 31) * (255 - amount) + (to & 31) * amount) / 255;
    return (uint16_t)(red << 11 | green << 5 | blue);
}

static void small_sprite(canvas_t c, int x, int y, int width, int height, const icon_t *icon,
    bool clip_corners)
{
    int first = c.top > y ? c.top - y : 0;
    int last = c.bottom < y + height ? c.bottom - y : height;
    for (int row = first; row < last; ++row) {
        int inset = 0;
        if (clip_corners) {
            int distance = row < height - 1 - row ? row : height - 1 - row;
            if (distance < 3) inset = 3 - distance;
        }
        for (int col = inset; col < width - inset; ++col) {
            int at = (row * icon->height / height) * icon->width + col * icon->width / width;
            uint8_t packed = icon->pixels[at / 2];
            int color = (at & 1 ? packed & 15 : packed >> 4) * 2;
            rect(c, x + col, y + row, 1, 1,
                (uint16_t)(icon->palette[color] << 8 | icon->palette[color + 1]));
        }
    }
}

static void gauge(canvas_t c, int y, const char *title, int value, int maximum,
    const uint16_t gradient[3], const match_signals_t *trail)
{
    enum { X = 105, W = 207, H = 15, PEAK = 4 };
    if (c.bottom <= y || c.top >= y + H) return;
    const bool low = trail && trail->low_hp;
    const int center = X + W / 2;
    const int baseline = y + (H - DISPLAY_GLYPH_HEIGHT) / 2;
    label(c, 89, baseline, 1, low ? RED : gradient[1], title);
    rect(c, X, y, W, H, BORDER);
    if (value >= 0 && maximum > 0) {
        int filled = value >= maximum ? W : (int)((int64_t)W * value / maximum);
        if (trail && trail->hp_trail_opacity && trail->hp_trail_from > value) {
            int from = trail->hp_trail_from >= maximum ? W :
                (int)((int64_t)W * trail->hp_trail_from / maximum);
            rect(c, X + filled, y, from - filled, H, mix_color(BORDER, GOLD, trail->hp_trail_opacity));
        }
        for (int row = 0; row < H && filled; ++row) {
            if (y + row < c.top || y + row >= c.bottom) continue;
            uint16_t color = row <= PEAK ?
                mix_color(gradient[0], gradient[1], (unsigned)(255 * row / PEAK)) :
                mix_color(gradient[1], gradient[2], (unsigned)(255 * (row - PEAK) / (H - 1 - PEAK)));
            if (low) color = mix_color(color, RED, 140 + trail->hp_glow / 3);
            rect(c, X, y + row, filled, 1, color);
        }
    }
    char now[8], max[8], value_text[18];
    compact(now, value);
    compact(max, maximum);
    snprintf(value_text, sizeof(value_text), "%s/%s", now, max);
    centered(c, center - 1, baseline, 1, BG, value_text);
    centered(c, center + 1, baseline, 1, BG, value_text);
    centered(c, center, baseline - 1, 1, BG, value_text);
    centered(c, center, baseline + 1, 1, BG, value_text);
    centered(c, center, baseline, 1, WHITE, value_text);
}

static void hero_panel(canvas_t c, const match_t *match, const match_signals_t *signals)
{
    if (c.bottom <= 34 || c.top >= 70) return;
    icon_t hero;
    const bool portrait = icon_find(match->hero_icon, &hero);
    if (portrait) small_sprite(c, 8, 37, 36, 27, &hero, false);
    else centered(c, 26, 44, 2, MUTED, "?");
    char name[8], level[8], level_label[12];
    const char *title = portrait && hero.title_length ? hero.title :
        match->hero[0] ? match->hero : "HERO";
    size_t length = portrait && hero.title_length ? hero.title_length : strlen(title);
    snprintf(name, sizeof(name), "%.*s", (int)(length > 6 ? 5 : length), title);
    if (length > 6) strcat(name, ".");
    label(c, 49, 37, fitted_scale(name, 37, 2), WHITE, name);
    compact(level, match->level);
    snprintf(level_label, sizeof(level_label), "LV %.4s", level);
    label(c, 49, 57, 1, MUTED, level_label);
    static const uint16_t hp[] = {RGB(89, 143, 59), RGB(109, 157, 73), RGB(59, 101, 45)};
    static const uint16_t mp[] = {RGB(56, 93, 159), RGB(83, 126, 202), RGB(52, 79, 136)};
    gauge(c, 36, "HP", match->health, match->max_health, hp, signals);
    gauge(c, 54, "MP", match->mana, match->max_mana, mp, NULL);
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

static int gpm_ceiling(const farm_minute_t *farm)
{
    int high = 1000;
    for (int i = 0; i < FARM_MINUTES; ++i) {
        if (farm[i].gpm > high) high = farm[i].gpm;
    }
    return ((high + 99) / 100) * 100;
}

static void farm_chart(canvas_t c, int x, int y, int width, int height,
    const farm_minute_t *farm)
{
    if (!farm || c.bottom <= y || c.top >= y + height) {
        return;
    }
    int max_hits = 1;
    int ceiling = gpm_ceiling(farm);
    for (int i = 0; i < FARM_MINUTES; ++i) {
        if (farm[i].last_hits > max_hits) {
            max_hits = farm[i].last_hits;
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
        int py = y + height - 3 - (height - 5) * farm[i].gpm / ceiling;
        if (previous_x >= 0) {
            line(c, previous_x, previous_y, px, py, GOLD);
        }
        rect(c, px - 1, py - 1, 3, 3, GOLD);
        previous_x = px;
        previous_y = py;
    }
}

static void death_panel(canvas_t c, const match_t *match)
{
    if (c.bottom <= 34 || c.top >= 71) return;
    rounded(c, 8, 34, 304, 37, SURFACE);
    rect(c, 12, 40, 2, 25, RED);
    label(c, 27, 49, 1, MUTED, "RESPAWN IN");
    char seconds[12];
    count_label(seconds, match->respawn);
    centered(c, 190, 42, 3, WHITE, seconds);
    label(c, 229, 49, 1, MUTED, "SECONDS");
}

static void buyback(canvas_t c, const match_t *match)
{
    if (c.bottom <= 128 || c.top >= 163) return;
    rounded(c, 165, 128, 147, 35, SURFACE);
    label(c, 172, 132, 1, MUTED, "BUYBACK");
    char cost[12] = "-", detail[24];
    if (match->buyback_cost > 0) snprintf(cost, sizeof(cost), "%u", (unsigned)match->buyback_cost);
    snprintf(detail, sizeof(detail), "COST %s", cost);
    label(c, 306 - (int)strlen(detail) * DISPLAY_GLYPH_ADVANCE, 132, 1, WHITE, detail);
    bool gold_known = match->buyback_cost > 0 && match->gold >= 0;
    int balance = gold_known ? match->gold - match->buyback_cost : 0;
    bool cooldown = match->buyback_cooldown > 0;
    if (gold_known && balance < 0) {
        char need[12];
        snprintf(need, sizeof(need), "%u", (unsigned)-balance);
        const bool tight = cooldown && strlen(need) > 6;
        if (!tight) label(c, 172, 147, 1, cooldown ? GOLD : RED, "NEED");
        int scale = fitted_scale(need, tight ? 65 : cooldown ? 37 : 100, 2);
        label(c, tight ? 172 : 200, 144 + (14 - scale * 7) / 2,
            scale, cooldown ? GOLD : RED, need);
    } else if (!cooldown) {
        bool ready = gold_known && match->buyback_cooldown == 0;
        label(c, 172, ready ? 144 : 147, ready ? 2 : 1, ready ? GREEN : MUTED,
            ready ? "READY" : "UNKNOWN");
    } else if (gold_known) {
        char reserve[8];
        compact(reserve, balance);
        snprintf(detail, sizeof(detail), "+%s", reserve);
        label(c, 172, 147, 1, MUTED, detail);
    }
    if (cooldown) {
        char time[16];
        time_label(time, match->buyback_cooldown);
        int scale = fitted_scale(time, 48, 2);
        const uint16_t accent = gold_known && balance < 0 ? GOLD : RED;
        if (strlen(time) <= 8) label(c, 241, 147, 1, accent, "CD");
        label(c, 306 - (int)strlen(time) * DISPLAY_GLYPH_ADVANCE * scale,
            144 + (14 - scale * 7) / 2, scale, accent, time);
    } else if (gold_known && balance >= 0) {
        char reserve[8];
        compact(reserve, balance);
        snprintf(detail, sizeof(detail), "+%s GOLD", reserve);
        label(c, 306 - (int)strlen(detail) * DISPLAY_GLYPH_ADVANCE, 147, 1, GOLD, detail);
    }
}

static void match_economy(canvas_t c, const match_t *match)
{
    if (c.bottom <= 168 || c.top >= 192) return;
    char net[10];
    compact_net(net, match);
    centered(c, 188, 168, 1, MUTED, "NET");
    centered(c, 188, 178, fitted_scale(net, 46, 2), WHITE, net);
    const int values[] = {match->gpm, match->xpm};
    const int centers[] = {239, 289};
    const char *const names[] = {"GPM", "XPM"};
    for (int i = 0; i < 2; ++i) {
        char value[8];
        compact(value, values[i]);
        centered(c, centers[i], 168, 1, MUTED, names[i]);
        centered(c, centers[i], 178, fitted_scale(value, 46, 2), WHITE, value);
    }
}

static const char *match_result(const match_t *match, uint16_t *color)
{
    if (match->team == TEAM_UNKNOWN || match->winner == TEAM_UNKNOWN) {
        *color = WHITE;
        return "MATCH COMPLETE";
    }
    bool won = match->team == match->winner;
    *color = won ? GREEN : RED;
    return won ? "VICTORY" : "DEFEAT";
}

static void result_hero(canvas_t c, int y, int width, int height, int name_x,
    int name_y, int name_width, const match_t *match)
{
    if (c.bottom <= y || c.top >= y + height) return;
    icon_t portrait;
    char name[25];
    if (icon_find(match->hero_icon, &portrait)) {
        small_sprite(c, 8, y, width, height, &portrait, true);
        snprintf(name, sizeof(name), "%.*s", (int)portrait.title_length, portrait.title);
    } else {
        rounded(c, 8, y, width, height, SURFACE);
        centered(c, 8 + width / 2, y + (height - 14) / 2, 2, MUTED, "?");
        name[0] = '\0';
    }
    if (!name[0]) snprintf(name, sizeof(name), "%s", match->hero[0] ? match->hero : "HERO UNKNOWN");
    int limit = (name_width + 1) / DISPLAY_GLYPH_ADVANCE;
    if ((int)strlen(name) > limit) {
        name[limit - 1] = '.';
        name[limit] = '\0';
    }
    label(c, name_x, name_y, fitted_scale(name, name_width, 2), WHITE, name);
    label(c, name_x, name_y + 21, 1, MUTED,
        match->team == TEAM_RADIANT ? "RADIANT" : match->team == TEAM_DIRE ? "DIRE" : "TEAM UNKNOWN");
}

static void result_header(canvas_t c, const match_t *match)
{
    if (c.top >= 32) return;
    char left[8], right[8], clock[16];
    count_label(left, team_score(match, TEAM_RADIANT));
    count_label(right, team_score(match, TEAM_DIRE));
    match_clock(clock, match->clock);
    label(c, 8, 4, 1, MUTED, "RAD");
    label(c, 289, 4, 1, MUTED, "DIRE");
    label(c, 8, 14, fitted_scale(left, 38, 2), GREEN, left);
    int scale = fitted_scale(right, 38, 2);
    label(c, 313 - (int)strlen(right) * DISPLAY_GLYPH_ADVANCE * scale, 14, scale, RED, right);
    scale = fitted_scale(clock, 180, 3);
    centered(c, 160, 4 + (21 - scale * DISPLAY_GLYPH_HEIGHT) / 2, scale, WHITE, clock);
    rect(c, 8, 31, 304, 1, BORDER);
}

static void result_stat(canvas_t c, int center, const char *title, const char *value, uint16_t color)
{
    centered(c, center, 91, 1, MUTED, title);
    centered(c, center, 102, fitted_scale(value, 91, 2), color, value);
}

static void result_delta(canvas_t c, int center, const char *title, int delta)
{
    centered(c, center, 209, 1, MUTED, title);
    char value[16] = "--";
    if (delta != GSI_UNKNOWN) snprintf(value, sizeof(value), "%+d", delta);
    centered(c, center, 219, fitted_scale(value, 84, 2),
        delta == GSI_UNKNOWN || delta == 0 ? MUTED : delta < 0 ? RED : GREEN, value);
}

static void result_farm(canvas_t c, const match_signals_t *signals)
{
    if (c.bottom <= 129 || c.top >= 199) return;
    label(c, 8, 129, 1, WHITE, "LAST 5M");
    rect(c, 249, 130, 3, 5, BLUE);
    label(c, 256, 129, 1, MUTED, "LH");
    rect(c, 287, 130, 3, 5, GOLD);
    label(c, 294, 129, 1, MUTED, "GPM");
    label(c, 8, 148, 1, MUTED, "PEAK GPM");
    char value[8];
    compact(value, signals ? signals->peak_gpm : GSI_UNKNOWN);
    label(c, 8, 158, fitted_scale(value, 80, 2), GOLD, value);
    label(c, 8, 175, 1, MUTED, "BEST LH/MIN");
    if (!signals || signals->best_last_hits < 0 || signals->best_minute < 0) {
        label(c, 8, 185, 1, MUTED, "--");
    } else {
        char best[20];
        compact(value, signals->best_last_hits);
        snprintf(best, sizeof(best), "%.5s AT MIN %d", value, signals->best_minute);
        if (strlen(best) > 13) snprintf(best, sizeof(best), "%.5s AT %d", value, signals->best_minute);
        label(c, 8, 185, 1, BLUE, best);
    }
    if (!signals) return;
    enum { CHART_X = 92, CHART_WIDTH = 220, STEP = CHART_WIDTH / FARM_MINUTES };
    farm_chart(c, CHART_X, 144, CHART_WIDTH, 44, signals->farm);
    for (int i = 0; i < FARM_MINUTES; ++i) {
        int minute = signals->farm_last_minute - (FARM_MINUTES - 1 - i);
        if (minute < 0) continue;
        count_label(value, minute);
        centered(c, CHART_X + STEP * i + STEP / 2, 190, 1, MUTED, value);
    }
}

static void summary(canvas_t c, const match_t *match, const match_signals_t *signals)
{
    result_header(c, match);
    if (c.bottom > 41 && c.top < 83) {
        result_hero(c, 42, 48, 36, 65, 44, 117, match);
        uint16_t color;
        const char *result = match_result(match, &color);
        int scale = fitted_scale(result, 125, 3);
        label(c, 313 - (int)strlen(result) * DISPLAY_GLYPH_ADVANCE * scale, 49, scale, color, result);
        uint8_t records = signals ? signals->records : 0;
        if (records) {
            const char *badge = records == (RECORD_GPM | RECORD_LH_AT_10) ? "BEST GPM / LH AT 10" :
                records & RECORD_GPM ? "BEST GPM" : "BEST LH AT 10";
            label(c, 313 - (int)strlen(badge) * DISPLAY_GLYPH_ADVANCE, 74, 1, GOLD, badge);
        }
    }
    if (c.bottom > 86 && c.top < 120) {
        char kda[27], gpm[8], net[10];
        match_kda(kda, match);
        compact(gpm, match->gpm);
        compact_net(net, match);
        rounded(c, 8, 86, 304, 34, SURFACE);
        rect(c, 110, 93, 1, 20, BORDER);
        rect(c, 209, 93, 1, 20, BORDER);
        result_stat(c, 61, "K/D/A", kda, WHITE);
        result_stat(c, 160, "GPM", gpm, GOLD);
        result_stat(c, 259, "NET", net, WHITE);
    }
    result_farm(c, signals);
    if (c.bottom > 204 && c.top < 234 && signals &&
        (signals->comparison.gpm != GSI_UNKNOWN || signals->comparison.lh_at_10 != GSI_UNKNOWN)) {
        rounded(c, 8, 204, 304, 30, SURFACE);
        label(c, 15, 210, 1, MUTED, "VS PREV MATCH");
        label(c, 15, 221, 1, WHITE, "SAME HERO");
        rect(c, 113, 210, 1, 18, BORDER);
        rect(c, 207, 210, 1, 18, BORDER);
        result_delta(c, 160, "GPM", signals->comparison.gpm);
        result_delta(c, 259, "LH AT 10", signals->comparison.lh_at_10);
    }
}

static void skill_levels(canvas_t c, int center, int y, const action_t *action, uint8_t new_level)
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
        if (new_level == i + 1) {
            rect(c, x - 1, y - 1, side + 2, side + 2, GOLD);
            rect(c, x, y, side, side, WHITE);
        } else {
            rect(c, x, y, side, side, color);
        }
    }
}

enum {
    FRAME_SIZE = 32, ICON_SIZE = FRAME_SIZE - 2, SKILL_FRAME_HEIGHT = 32, ITEM_FRAME_HEIGHT = 28,
    SKILL_Y = 81, ITEM_Y = 128, ITEM_ROW_STEP = 33, SPECIAL_X = 124,
    TP_Y = ITEM_Y + ITEM_ROW_STEP, STRIP_Y = 199,
};

_Static_assert(8 + (GSI_ABILITY_SLOTS - 1) * 37 + FRAME_SIZE <= 231 &&
    SPECIAL_X + FRAME_SIZE <= 165 && TP_Y + ITEM_FRAME_HEIGHT <= STRIP_Y,
    "The inventory and abilities must fit their regions");

static void action_frame(canvas_t c, int x, int y, int height, uint16_t edge)
{
    rounded(c, x, y, FRAME_SIZE, height, edge);
    rounded(c, x + 1, y + 1, ICON_SIZE, height - 2, TILE);
}

static bool action_icon(canvas_t c, int x, int y, int height, uint32_t id, bool dim)
{
    icon_t icon;
    if (!icon_find(id, &icon) || icon.width > ICON_SIZE || icon.height > height - 2) {
        return false;
    }
    sprite(c, x + (FRAME_SIZE - icon.width) / 2, y + (height - icon.height) / 2, &icon, dim, true);
    return true;
}

static void action_status(canvas_t c, int x, int y, int height, const char *status, int seconds)
{
    char cooldown[6];
    uint16_t color = MUTED;
    if (seconds > 0) {
        if (seconds > 9999) {
            strcpy(cooldown, "9999+");
        } else {
            snprintf(cooldown, sizeof(cooldown), "%uS", (unsigned)seconds);
        }
        status = cooldown;
        color = GOLD;
    }
    const int width = (int)strlen(status) * DISPLAY_GLYPH_ADVANCE + 2;
    int badge = width < ICON_SIZE ? width : ICON_SIZE;
    int status_y = y + (height - 12) / 2;
    rect(c, x + (FRAME_SIZE - badge) / 2, status_y, badge, 12, BG);
    centered(c, x + FRAME_SIZE / 2, status_y + 2, 1, color, status);
}

static void action_charges(canvas_t c, int x, int y, int height, int count)
{
    char charges[4];
    snprintf(charges, sizeof(charges), "%u", (unsigned)(count > 999 ? 999 : count));
    int width = (int)strlen(charges) * DISPLAY_GLYPH_ADVANCE + 4;
    int badge_x = x + FRAME_SIZE - 2 - width;
    int badge_y = y + height - 13;
    rect(c, badge_x, badge_y, width, 11, BG);
    centered(c, badge_x + width / 2, badge_y + 2, 1, WHITE, charges);
}

static void action_progress(canvas_t c, int x, int y, int height, uint8_t progress)
{
    if (!progress) return;
    const int width = FRAME_SIZE - 4;
    rect(c, x + 2, y + height - 1, width, 1, BORDER);
    rect(c, x + 2, y + height - 1, (width * progress + 99) / 100, 1, GOLD);
}

static void action_slots(canvas_t c, const action_t *actions, int count, bool items,
    const match_signals_t *signals)
{
    const uint8_t *glow = signals ? (items ? signals->item_glow : signals->ability_glow) : NULL;
    const uint8_t *progress = signals ? (items ? signals->item_progress : signals->skill_progress) : NULL;
    const uint8_t locks = signals ? (items ? signals->item_locks : signals->skill_locks) : 0;
    const int height = items ? ITEM_FRAME_HEIGHT : SKILL_FRAME_HEIGHT;
    if (items ? (c.bottom <= ITEM_Y || c.top >= TP_Y + height) :
        (c.bottom <= SKILL_Y || c.top >= 122)) return;
    for (int i = 0; i < count; ++i) {
        bool neutral = items && i == GSI_ITEM_SLOTS - 1;
        int x = neutral ? SPECIAL_X : items ? 8 + i % 3 * 36 : 8 + i * 37;
        int y = neutral ? ITEM_Y : items ? ITEM_Y + i / 3 * ITEM_ROW_STEP : SKILL_Y;
        if (c.bottom <= y || c.top >= y + height + (items ? 0 : 8)) continue;
        int center = x + FRAME_SIZE / 2;
        const action_t *action = &actions[i];
        if (!action->name[0]) {
            rect(c, x + 12, y + height / 2, 8, 1, neutral ? BLUE : BORDER);
            continue;
        }

        bool cooldown = action->cooldown > 0;
        bool unlearned = action->level == 0;
        // can_cast can drop during another spell's cast animation.
        bool locked = (locks & (1u << i)) != 0;
        bool ready = !locked && !unlearned && !action->passive && action->cooldown == 0 &&
            (items ? action->can_cast == 1 : action->level > 0);
        uint16_t edge = action->ultimate ? GOLD : neutral ? BLUE : ready ? GREEN : BORDER;
        if (glow && glow[i]) edge = mix_color(items ? GREEN : edge, WHITE, glow[i]);
        action_frame(c, x, y, height, edge);
        if (!action_icon(c, x, y, height, action->icon, cooldown || unlearned)) {
            char first[5], rest[5];
            snprintf(first, sizeof(first), "%.4s", action->name);
            snprintf(rest, sizeof(rest), "%.4s", action->name + strlen(first));
            centered(c, center, y + (cooldown || unlearned ? 2 : 6), 1, WHITE, first);
            if (rest[0] && !cooldown && !unlearned) centered(c, center, y + 16, 1, WHITE, rest);
        }
        if (cooldown || unlearned || locked) {
            action_status(c, x, y, height, locked ? "LOCK" : "LV 0",
                cooldown && !unlearned ? action->cooldown : 0);
        } else if (action->charges > 0) {
            action_charges(c, x, y, height, action->charges);
        }
        if (!items) {
            skill_levels(c, center, y + 34, action, signals ? signals->skill_levels[i] : 0);
        }
        if (ready) {
            rect(c, center - 9, y + height - 1, 18, 1, GREEN);
        } else if (cooldown && progress) {
            action_progress(c, x, y, height, progress[i]);
        }
    }
}

static void teleport_slot(canvas_t c, const match_t *match, const match_signals_t *signals)
{
    if (c.bottom <= TP_Y || c.top >= TP_Y + ITEM_FRAME_HEIGHT) {
        return;
    }
    const action_t *tp = &match->teleport;
    bool present = tp->name[0] != '\0';
    key_action_t action = match_teleport_state(match);
    bool ready = action.state == KEY_READY;
    const uint8_t glow = signals ? signals->teleport_glow : 0;
    const bool locked = signals && signals->teleport_lock;
    int seconds = present && tp->cooldown > 0 ? tp->cooldown : 0;
    int y = TP_Y;
    int center = SPECIAL_X + FRAME_SIZE / 2;
    uint16_t edge = ready ? mix_color(GREEN, WHITE, glow) : seconds > 0 ? GOLD : BORDER;
    action_frame(c, SPECIAL_X, y, ITEM_FRAME_HEIGHT, edge);
    if (!action_icon(c, SPECIAL_X, y, ITEM_FRAME_HEIGHT, present ? tp->icon : icon_id("item_tpscroll"),
        action.state == KEY_EMPTY || seconds > 0)) {
        centered(c, center, y + 3, 1, MUTED, "TP");
    }
    if (!ready) {
        action_status(c, SPECIAL_X, y, ITEM_FRAME_HEIGHT, action.state == KEY_EMPTY ? "EMPTY" :
            locked && action.state == KEY_BLOCKED ? "LOCK" : "--", seconds);
    } else if (tp->charges > 0) {
        action_charges(c, SPECIAL_X, y, ITEM_FRAME_HEIGHT, tp->charges);
    }
    if (ready) rect(c, center - 9, y + ITEM_FRAME_HEIGHT - 1, 18, 1, GREEN);
    else if (seconds && signals) action_progress(c, SPECIAL_X, y, ITEM_FRAME_HEIGHT, signals->teleport_progress);
}

static void farm_stats(canvas_t c, const match_t *match, const match_signals_t *signals)
{
    if (c.bottom <= 81 || c.top >= 122) return;
    rect(c, 231, 83, 1, 32, BORDER);
    char last_hits[8], denies[8], text[24];
    compact(last_hits, match->last_hits);
    compact(denies, match->denies);
    snprintf(text, sizeof(text), "%.5s / %.5s", last_hits, denies);
    centered(c, 272, 83, 1, MUTED, "LH / DN");
    centered(c, 272, 93, 1, WHITE, text);
    if (signals && signals->live_lh_hint) {
        const int delta = signals->live_lh_delta;
        compact(last_hits, delta < 0 ? -delta : delta);
        snprintf(text, sizeof(text), "LH AT 10 %c%.4s", delta < 0 ? '-' : '+', last_hits);
        centered(c, 272, 102, 1, delta < 0 ? RED : delta > 0 ? GREEN : MUTED, text);
        centered(c, 272, 112, 1, MUTED, "VS LAST");
        return;
    }
    int total = 0;
    if (signals) {
        for (int i = 0; i < FARM_MINUTES; ++i) {
            if (signals->farm[i].last_hits < 0) {
                return;
            }
            total += signals->farm[i].last_hits;
        }
        compact(last_hits, total);
        snprintf(text, sizeof(text), "+%.5s LH/5M", last_hits);
        centered(c, 272, 106, 1, MUTED, text);
    }
}

static void storage_hints(canvas_t c, const match_t *match)
{
    if (c.bottom <= 190 || c.top >= 197) return;
    key_action_t actions[KEY_ACTION_COUNT];
    match_key_actions(match, actions);
    const char *const storage[] = {"BAG", "STASH"};
    for (int key = KEY_BKB; key <= KEY_BLINK; ++key) {
        const key_state_t state = actions[key].state;
        if (state != KEY_BAG && state != KEY_STASH) continue;
        char value[16];
        snprintf(value, sizeof(value), "%s %s", key == KEY_BKB ? "BKB" : "BLINK", storage[state - KEY_BAG]);
        label(c, key == KEY_BKB ? 8 : 81, 190, 1, GOLD, value);
    }
}

static void event_item_details(canvas_t c, const match_notice_t *notice)
{
    label(c, 22, 211, 1, GOLD, "NEW ITEM");
    for (int i = 0; i < 2 && notice->items[i].icon; ++i) {
        const notice_item_t *item = &notice->items[i];
        int x = 98 + 84 * i;
        icon_t icon;
        if (icon_find(item->icon, &icon)) small_sprite(c, x, 206, 20, 17, &icon, false);
        char clock[16];
        time_label(clock, item->clock);
        label(c, x + 24, 211, 1, WHITE, clock);
    }
    if (notice->value > 2) {
        char extra[8], value[12];
        compact(extra, notice->value - 2);
        snprintf(value, sizeof(value), "+%s", extra);
        label(c, 267, 211, 1, MUTED, value);
    }
}

static void fight_text(char text[48], fight_delta_t fight)
{
    const int counts[] = {fight.kills, fight.deaths, fight.assists};
    const char *const names[] = {"KILL", "DEATH", "ASSIST"};
    size_t used = 0;
    for (int i = 0; i < 3; ++i) {
        if (!counts[i]) continue;
        char count[8];
        count_label(count, counts[i]);
        used += (size_t)snprintf(text + used, 48 - used, "%s+%s %s%s", used ? " / " : "",
            count, names[i], counts[i] == 1 ? "" : "S");
    }
}

static void prep_value(char out[10], key_action_t action)
{
    if (action.state == KEY_COOLDOWN) {
        snprintf(out, 10, "%uS", (unsigned)(action.seconds > 9999 ? 9999 : action.seconds));
        return;
    }
    const char *value = action.state == KEY_READY ? "READY" : action.state == KEY_BLOCKED ? "LOCK" :
        action.state == KEY_EMPTY ? "EMPTY" : action.state == KEY_UNLEARNED ? "LV 0" : "-";
    strcpy(out, value);
}

typedef enum {
    OBJECTIVE_ICON_ROSHAN, OBJECTIVE_ICON_SHIELD, OBJECTIVE_ICON_TORMENTOR,
    OBJECTIVE_ICON_WATER, OBJECTIVE_ICON_POWER, OBJECTIVE_ICON_BOUNTY, OBJECTIVE_ICON_LOTUS,
} objective_icon_t;

static const uint16_t objective_icons[][12] = {
    [OBJECTIVE_ICON_ROSHAN] = {0x801, 0xc03, 0x606, 0x3fc, 0x7fe, 0xef7, 0xef7, 0x7fe, 0x30c, 0x39c, 0x1f8, 0x090},
    [OBJECTIVE_ICON_TORMENTOR] = {0x060, 0x0f0, 0x198, 0x36c, 0x6f6, 0xdfb, 0xdfb, 0x6f6, 0x36c, 0x198, 0x0f0, 0x060},
    [OBJECTIVE_ICON_WATER] = {0x060, 0x0f0, 0x0f0, 0x1f8, 0x3fc, 0x37c, 0x6fe, 0x6fe, 0x7fe, 0x3fc, 0x1f8, 0x060},
    [OBJECTIVE_ICON_POWER] = {0x038, 0x070, 0x0e0, 0x1c0, 0x3fe, 0x3fc, 0x078, 0x0f0, 0x1e0, 0x1c0, 0x380, 0x300},
    [OBJECTIVE_ICON_BOUNTY] = {0x0f0, 0x30c, 0x462, 0xcf3, 0x983, 0x8e1, 0x839, 0xcf1, 0xc63, 0x402, 0x30c, 0x0f0},
    [OBJECTIVE_ICON_LOTUS] = {0x060, 0x0f0, 0x1f8, 0x9f9, 0xcf3, 0xe67, 0x76e, 0x7fe, 0x3fc, 0x0f0, 0x3fc, 0x0f0},
    [OBJECTIVE_ICON_SHIELD] = {0x0f0, 0x3fc, 0x7fe, 0x666, 0x666, 0x7fe, 0x3fc, 0x39c, 0x198, 0x0f0, 0x060, 0x060},
};

static void objective_icon(canvas_t c, int x, int y, objective_icon_t kind, uint16_t tint, bool dim)
{
    icon_t aegis;
    if (kind == OBJECTIVE_ICON_SHIELD && icon_find(icon_id("item_aegis"), &aegis)) {
        small_sprite(c, x - 2, y - 1, 16, 14, &aegis, dim);
        return;
    }
    for (int row = 0; row < 12; ++row) {
        if (y + row < c.top || y + row >= c.bottom) continue;
        const uint16_t pixels = objective_icons[kind][row];
        for (int col = 0; col < 12; ++col) {
            if (pixels & (0x800u >> col)) rect(c, x + col, y + row, 1, 1, tint);
        }
    }
}

static void objective_cell(canvas_t c, int x, int y, objective_icon_t icon, uint16_t accent, objective_timer_t timer)
{
    if (c.bottom <= y || c.top >= y + 18) return;
    char value[35] = "--", first[16], last[16];
    uint16_t color = WHITE;
    switch (timer.kind) {
    case TIMER_COUNTDOWN:
        time_label(value, timer.seconds);
        if (timer.seconds <= 12) color = GOLD;
        break;
    case TIMER_MAXIMUM:
        time_label(first, timer.seconds);
        snprintf(value, sizeof(value), "~%s", first);
        if (timer.seconds <= 12) color = GOLD;
        break;
    case TIMER_RANGE:
        time_label(first, timer.seconds);
        time_label(last, timer.upper_seconds);
        snprintf(value, sizeof(value), "%s-%s", first, last);
        if (timer.seconds <= 12) color = GOLD;
        break;
    case TIMER_WINDOW:
        time_label(first, timer.seconds);
        snprintf(value, sizeof(value), "OPEN %s", first);
        color = GOLD;
        break;
    case TIMER_CHECK: strcpy(value, "CHECK MAP"); color = MUTED; break;
    case TIMER_ALIVE: strcpy(value, "ALIVE"); color = GREEN; break;
    default: color = MUTED; break;
    }
    const bool unknown = timer.kind == TIMER_NONE;
    rounded(c, x, y, 98, 18, SURFACE);
    rounded(c, x + 3, y + 2, 20, 14, TILE);
    objective_icon(c, x + 7, y + 3, icon, unknown ? MUTED : accent, unknown);
    const int scale = fitted_scale(value, 70, 2);
    centered(c, x + 61, y + (18 - DISPLAY_GLYPH_HEIGHT * scale) / 2, scale, color, value);
}

static void objective_panel(canvas_t c, const objective_view_t *view)
{
    const uint16_t violet = RGB(188, 156, 255);
    objective_cell(c, 8, STRIP_Y + 1, OBJECTIVE_ICON_ROSHAN, RED, view->roshan);
    objective_cell(c, 111, STRIP_Y + 1, OBJECTIVE_ICON_SHIELD, GOLD, view->aegis);
    objective_cell(c, 214, STRIP_Y + 1, OBJECTIVE_ICON_TORMENTOR, violet, view->tormentor);
    objective_cell(c, 8, STRIP_Y + 21, view->water ? OBJECTIVE_ICON_WATER : OBJECTIVE_ICON_POWER,
        view->water ? BLUE : violet, view->river);
    objective_cell(c, 111, STRIP_Y + 21, OBJECTIVE_ICON_BOUNTY, GOLD, view->bounty);
    objective_cell(c, 214, STRIP_Y + 21, OBJECTIVE_ICON_LOTUS, GREEN, view->lotus);
}

static void match_strip(canvas_t c, screen_t screen, const match_t *match,
    const dashboard_link_t *link, const match_signals_t *signals)
{
    if (c.bottom <= STRIP_Y) return;
    if (screen == SCREEN_LAST_FRAME) {
        char age[12] = "--";
        if (link->packet_age >= 0) snprintf(age, sizeof(age), "%uS", (unsigned)link->packet_age);
        rounded(c, 8, STRIP_Y, 304, 33, SURFACE);
        rect(c, 14, 205, 2, 21, GOLD);
        label(c, 22, 208, 2, GOLD, "GSI STALE");
        label(c, 306 - (int)strlen(age) * DISPLAY_GLYPH_ADVANCE * 2, 208, 2, GOLD, age);
        return;
    }
    const char *status = NULL;
    const match_notice_t *notice = NULL;
    char text[48];
    uint16_t color = GOLD;
    bool both = false;
    bool fight = false;
    if (match->paused) {
        status = "PAUSED";
    } else if (match->phase == MATCH_PRE_GAME) {
        status = "PRE GAME";
        color = MUTED;
    } else if (signals && (signals->buyback_ready_hint || signals->teleport_empty_hint)) {
        both = signals->buyback_ready_hint && signals->teleport_empty_hint;
        status = signals->buyback_ready_hint ? "BUYBACK READY" : "NO TP SCROLLS";
        color = signals->buyback_ready_hint ? GREEN : GOLD;
    } else if (signals && signals->respawn_hint && !signals->low_hp) {
        status = "RESPAWNED";
        color = BLUE;
    } else if (signals && (signals->fight.kills || signals->fight.deaths || signals->fight.assists)) {
        fight_text(text, signals->fight);
        status = text;
        color = signals->fight.deaths ? RED : GREEN;
        fight = true;
    } else if (signals && signals->notice.kind != NOTICE_NONE && signals->notice.kind != NOTICE_LOW_HP) {
        notice = &signals->notice;
        color = notice_text(notice, text);
        status = text;
    }
    if (!status) {
        if (signals && signals->objectives.show) {
            objective_panel(c, &signals->objectives);
            return;
        }
        rect(c, 8, STRIP_Y, 304, 1, BORDER);
        return;
    }
    rounded(c, 8, STRIP_Y, 304, 33, SURFACE);
    rect(c, 14, 205, 2, 21, color);
    if (match->phase == MATCH_PRE_GAME && screen == SCREEN_MATCH && !match->paused) {
        key_action_t actions[KEY_ACTION_COUNT];
        match_key_actions(match, actions);
        char tp[10], ult[10], detail[46];
        prep_value(tp, actions[KEY_TP]);
        prep_value(ult, actions[KEY_ULT]);
        bool known = match->buyback_cost > 0 && match->gold >= 0 && match->buyback_cooldown >= 0;
        const char *bb = !known ? "-" : match->buyback_cooldown > 0 ? "CD" :
            match->gold < match->buyback_cost ? "NEED GOLD" : "READY";
        label(c, 22, 205, 1, MUTED, "PRE GAME");
        snprintf(detail, sizeof(detail), "TP %s / ULT %s / BB %s", tp, ult, bb);
        label(c, 22, 218, 1, WHITE, detail);
    } else if (both) {
        label(c, 22, 212, 1, GREEN, status);
        label(c, 176, 212, 1, GOLD, "NO TP SCROLLS");
    } else if (notice && notice->kind == NOTICE_ITEM && notice->items[0].icon) {
        event_item_details(c, notice);
    } else if (fight) {
        int count = 0;
        icon_t icons[3];
        for (int i = 0; i < 3; ++i) {
            if (icon_find(signals->fight_ready_icons[i], &icons[count])) ++count;
        }
        const int available = 280 - count * 23;
        const bool separate = count && (int)strlen(status) * DISPLAY_GLYPH_ADVANCE > available;
        const int scale = fitted_scale(status, separate ? 280 : available, separate ? 1 : 2);
        label(c, 22, separate ? 204 : STRIP_Y + (33 - 7 * scale) / 2, scale, color, status);
        for (int i = 0; i < count; ++i) {
            const int x = 306 - (count - i) * 23;
            small_sprite(c, x, separate ? 214 : 207, 18, 16, &icons[i], false);
            rect(c, x + 3, separate ? 230 : 223, 12, 1, GREEN);
        }
    } else {
        int scale = fitted_scale(status, 280, 2);
        label(c, 22, STRIP_Y + (33 - 7 * scale) / 2, scale, color, status);
    }
}

static void service_link_field(canvas_t c, int center, int width, const char *label,
    const char *value, uint16_t color)
{
    int scale = fitted_scale(value, width, 2);
    centered(c, center, 176, 1, MUTED, label);
    centered(c, center, 194 + (14 - DISPLAY_GLYPH_HEIGHT * scale) / 2, scale, color, value);
}

static void service_connection(canvas_t c, screen_t screen, const dashboard_link_t *link)
{
    if (c.bottom <= 165 || c.top >= 221) return;
    const bool wifi = link->ip[0] != '\0';
    gsi_source_t source = link->source;
    if (screen != SCREEN_STALE &&
        ((source == GSI_SOURCE_USB && !link->usb) || (source == GSI_SOURCE_WIFI && !wifi))) {
        source = GSI_SOURCE_NONE;
    }
    if (source == GSI_SOURCE_NONE) {
        source = link->usb ? GSI_SOURCE_USB : wifi ? GSI_SOURCE_WIFI : GSI_SOURCE_NONE;
    }
    const char *transport = source == GSI_SOURCE_USB ? "USB" : source == GSI_SOURCE_WIFI ? "WI-FI" : "--";
    const bool connected = source == GSI_SOURCE_USB ? link->usb : wifi;
    rounded(c, 12, 165, 296, 56, SURFACE);
    rect(c, 91, 174, 1, 38, BORDER);
    rect(c, 246, 174, 1, 38, BORDER);
    service_link_field(c, 51, 70, "TRANSPORT", transport,
        source == GSI_SOURCE_NONE ? MUTED : connected ? GREEN : RED);
    service_link_field(c, 168, 144, "IP ADDRESS", wifi ? link->ip : "--", wifi ? WHITE : MUTED);
    service_link_field(c, 277, 52, "PORT", wifi ? "8080" : "--", wifi ? WHITE : MUTED);
}

static void service_heading(canvas_t c, const char *title, uint16_t color)
{
    if (c.top >= 66) return;
    label(c, 12, 12, 1, MUTED, "ANCIENT PULSE");
    rect(c, 12, 29, 296, 1, BORDER);
    label(c, 12, 42, fitted_scale(title, 296, 3), color, title);
    rect(c, 12, 65, 296, 1, color);
}

static void diagnostic_row(canvas_t c, int y, const char *title, const char *value, uint16_t color)
{
    if (c.bottom <= y || c.top >= y + 23) return;
    const int scale = fitted_scale(value, 203, 2);
    label(c, 20, y + 8, 1, MUTED, title);
    label(c, 301 - (int)strlen(value) * DISPLAY_GLYPH_ADVANCE * scale,
        y + (23 - DISPLAY_GLYPH_HEIGHT * scale) / 2, scale, color, value);
}

static void recovery_screen(canvas_t c, const dashboard_link_t *link)
{
    service_heading(c, "WI-FI RECOVERY", GOLD);
    label(c, 12, 76, 1, MUTED, "JOIN THIS NETWORK ON YOUR PC");
    if (c.bottom > 92 && c.top < 183) {
        rounded(c, 12, 92, 296, 91, SURFACE);
        rect(c, 20, 135, 280, 1, BORDER);
        label(c, 20, 101, 1, MUTED, "NETWORK NAME");
        const char *name = link->ap_name[0] ? link->ap_name : "--";
        label(c, 20, 112, fitted_scale(name, 280, 3), WHITE, name);
        label(c, 20, 142, 1, MUTED, "WI-FI PASSWORD / SETUP KEY");
        const char *key = link->ap_key[0] ? link->ap_key : "--";
        label(c, 20, 153, fitted_scale(key, 280, 3), GOLD, key);
    }
    const char *address = link->ap_ip[0] ? link->ap_ip : "--";
    label(c, 12, 194, 1, MUTED, "SETUP IP");
    label(c, 309 - (int)strlen(address) * DISPLAY_GLYPH_ADVANCE, 194, 1, WHITE, address);
    rect(c, 12, 207, 296, 1, BORDER);
    label(c, 12, 216, 1, WHITE, "OPEN DEVICE IN ANCIENT PULSE");
    label(c, 12, 229, 1, WHITE, "ENABLE RECOVERY NETWORK SETUP");
}

static void startup_screen(canvas_t c)
{
    service_heading(c, "STARTING ANCIENT PULSE", BLUE);
    label(c, 12, 76, 1, WHITE, "INITIALIZING DEVICE SERVICES");
    rounded(c, 12, 98, 296, 70, SURFACE);
    diagnostic_row(c, 98, "DISPLAY", "READY", GREEN);
    rect(c, 20, 121, 280, 1, BORDER);
#if defined(CONFIG_TRACKER_HAS_WIFI) && defined(CONFIG_TRACKER_HAS_USB)
    diagnostic_row(c, 122, "TRANSPORTS", "USB / WI-FI", WHITE);
#elif defined(CONFIG_TRACKER_HAS_WIFI)
    diagnostic_row(c, 122, "TRANSPORT", "WI-FI", WHITE);
#else
    diagnostic_row(c, 122, "TRANSPORT", "USB", WHITE);
#endif
    rect(c, 20, 145, 280, 1, BORDER);
    diagnostic_row(c, 146, "GSI FEED", "STARTING", BLUE);
}

static void diagnostic_data(canvas_t c, const dashboard_link_t *link, match_feed_t feed)
{
    if (c.bottom <= 92 || c.top >= 187) return;
    rounded(c, 12, 92, 296, 95, SURFACE);
    for (int y = 115; y <= 162; y += 23) rect(c, 20, y, 280, 1, BORDER);
    const char *gsi = feed == MATCH_FEED_LOST ? "LOST" : link->packet_age < 0 ? "NO PACKETS" :
        feed == MATCH_FEED_STALE ? "STALE" : "RECEIVING";
    uint16_t gsi_color = feed == MATCH_FEED_LOST ? RED : link->packet_age < 0 ? MUTED :
        feed == MATCH_FEED_STALE ? GOLD : GREEN;
    diagnostic_row(c, 92, "GSI FEED", gsi, gsi_color);

    char last[32] = "--";
    if (link->packet_age >= 0) {
        const char *source = link->source == GSI_SOURCE_USB ? "USB" :
            link->source == GSI_SOURCE_WIFI ? "WI-FI" : "";
        snprintf(last, sizeof(last), "%s%s%u%sS AGO", source, source[0] ? " / " : "",
            (unsigned)link->packet_age, link->packet_age >= 999 ? "+" : "");
    }
    diagnostic_row(c, 116, "LAST PACKET", last, link->packet_age < 0 ? MUTED : WHITE);

#ifdef CONFIG_TRACKER_HAS_USB
    diagnostic_row(c, 139, "USB LINK", link->usb ? "CONNECTED" : "DISCONNECTED", link->usb ? GREEN : MUTED);
#else
    diagnostic_row(c, 139, "USB LINK", "DISABLED", MUTED);
#endif
#ifdef CONFIG_TRACKER_HAS_WIFI
    if (link->ip[0]) {
        char endpoint[24];
        snprintf(endpoint, sizeof(endpoint), "%s:8080", link->ip);
        diagnostic_row(c, 162, "WI-FI", endpoint, GREEN);
    } else {
        const char *status = !link->wifi_available ? "UNAVAILABLE" : link->ap_name[0] ? "RECOVERY AP" :
            !link->wifi_configured ? "NOT SET UP" : "NO IP";
        diagnostic_row(c, 162, "WI-FI", status, link->wifi_available ? GOLD : RED);
    }
#else
    diagnostic_row(c, 162, "WI-FI", "DISABLED", MUTED);
#endif
}

static void diagnostic_screen(canvas_t c, screen_t screen, const dashboard_link_t *link, match_phase_t phase)
{
    match_feed_t feed = screen == SCREEN_STALE ? MATCH_FEED_LOST :
        link->packet_age >= 0 && match_feed_state((int64_t)link->packet_age * 1000000) != MATCH_FEED_FRESH ?
            MATCH_FEED_STALE : MATCH_FEED_FRESH;
    bool receiving = link->packet_age >= 0 && feed == MATCH_FEED_FRESH;
    const char *title = receiving ? "WAITING FOR MATCH" : "WAITING FOR GSI";
    const char *subtitle = receiving ? "GSI PACKETS ARE ARRIVING" : "NO CURRENT GAME DATA";
    const char *hint = receiving ? "START OR JOIN A MATCH IN DOTA 2" : "OPEN ANCIENT PULSE ON THE PC";
    const char *detail = receiving ? "" : "CHECK DOTA 2 GAME STATE INTEGRATION";
    uint16_t color = BLUE;

    if (screen == SCREEN_STALE) {
        title = "GSI SIGNAL LOST";
        color = RED;
        if (link->source == GSI_SOURCE_USB && !link->usb) {
            subtitle = "LAST USB LINK IS DISCONNECTED";
            hint = "CHECK THE USB CABLE";
            detail = "";
        } else if (link->source == GSI_SOURCE_WIFI && !link->ip[0]) {
            subtitle = "WI-FI HAS NO IP ADDRESS";
#ifdef CONFIG_TRACKER_HAS_USB
            hint = "CHECK WI-FI OR CONNECT USB";
#else
            hint = "CHECK THE WI-FI NETWORK";
#endif
            detail = "";
        } else {
            subtitle = "NO RECENT GAME DATA";
            hint = "CHECK DOTA 2 AND ANCIENT PULSE ON PC";
            detail = "";
        }
    } else if (phase == MATCH_SPECTATOR) {
        title = "SPECTATING";
        subtitle = "PLAYER HUD IS UNAVAILABLE";
        hint = "JOIN AS A PLAYER FOR MATCH STATS";
        detail = "";
    } else if (screen == SCREEN_WIFI) {
#ifdef CONFIG_TRACKER_HAS_WIFI
        if (!link->wifi_available) {
            title = "WI-FI UNAVAILABLE";
            subtitle = "NETWORK SERVICE DID NOT START";
            hint = "RESTART THE DEVICE";
            color = RED;
        } else if (!link->wifi_configured) {
            title = "WI-FI NOT SET UP";
            subtitle = "WAITING FOR RECOVERY NETWORK";
            hint = "THEN OPEN DEVICE IN ANCIENT PULSE";
            color = GOLD;
        } else {
            title = "CONNECTING WI-FI";
            subtitle = "WAITING FOR AN IP ADDRESS";
#ifdef CONFIG_TRACKER_HAS_USB
            hint = "CHECK THE NETWORK OR CONNECT USB";
#else
            hint = "CHECK THE WI-FI NETWORK";
#endif
        }
#else
        title = "CONNECT USB";
        subtitle = "NO USB LINK";
        hint = "CONNECT THE USB CABLE";
#endif
        detail = "";
    }
    service_heading(c, title, color);
    label(c, 12, 76, 1, MUTED, subtitle);
    diagnostic_data(c, link, feed);
    rect(c, 12, 203, 2, detail[0] ? 26 : 15, color);
    label(c, 22, 206, 1, WHITE, hint);
    if (detail[0]) label(c, 22, 220, 1, MUTED, detail);
}

static void draft_screen(canvas_t c, const dashboard_link_t *link)
{
    if (c.top < 30) {
        label(c, 12, 12, 1, MUTED, "ANCIENT PULSE");
        rect(c, 12, 29, 296, 1, BORDER);
    }
    if (c.bottom > 52 && c.top < 142) {
        rect(c, 12, 52, 2, 52, BLUE);
        label(c, 21, 52, 3, BLUE, "HERO");
        label(c, 21, 79, 3, BLUE, "SELECTION");
        label(c, 21, 122, 1, WHITE, "THE MATCH HUD OPENS");
        label(c, 21, 135, 1, WHITE, "WHEN THE GAME STARTS");
        char age[12] = "--";
        if (link->packet_age >= 0) snprintf(age, sizeof(age), "%uS", (unsigned)link->packet_age);
        int scale = fitted_scale(age, 73, 4);
        rounded(c, 221, 52, 87, 83, SURFACE);
        centered(c, 264, 65, 1, MUTED, "LAST GSI");
        centered(c, 264, 90 + (28 - DISPLAY_GLYPH_HEIGHT * scale) / 2, scale,
            link->packet_age < 0 ? MUTED : WHITE, age);
    }
    service_connection(c, SCREEN_MATCH, link);
}

static void last_match_screen(canvas_t c, const dashboard_link_t *link, const match_t *match)
{
    if (c.top < 29) {
        label(c, 8, 10, 1, MUTED, "ANCIENT PULSE");
        label(c, 223, 10, 1, BLUE, "WAITING FOR GSI");
        rect(c, 8, 28, 304, 1, BORDER);
    }
    if (c.bottom > 42 && c.top < 152) {
        label(c, 8, 42, 1, MUTED, "LAST MATCH");
        result_hero(c, 57, 56, 42, 75, 63, 86, match);
        uint16_t color;
        const char *result = match_result(match, &color);
        label(c, 8, 110, fitted_scale(result, 149, 3), color, result);
        char value[8], score[16];
        count_label(value, team_score(match, TEAM_RADIANT));
        snprintf(score, sizeof(score), "RAD %s", value);
        label(c, 8, 141, 1, GREEN, score);
        count_label(value, team_score(match, TEAM_DIRE));
        snprintf(score, sizeof(score), "DIRE %s", value);
        label(c, 149 - (int)strlen(score) * DISPLAY_GLYPH_ADVANCE, 141, 1, RED, score);

        rounded(c, 169, 42, 143, 110, SURFACE);
        char clock[16], kda[27], gpm[8];
        match_clock(clock, match->clock);
        match_kda(kda, match);
        compact(gpm, match->gpm);
        const char *const titles[] = {"TIME", "K/D/A", "GPM"};
        const char *const values[] = {clock, kda, gpm};
        for (int i = 0; i < 3; ++i) {
            int y = 52 + i * 34;
            int scale = fitted_scale(values[i], 82, 2);
            label(c, 177, y + 4, 1, MUTED, titles[i]);
            label(c, 303 - (int)strlen(values[i]) * DISPLAY_GLYPH_ADVANCE * scale,
                y + (14 - DISPLAY_GLYPH_HEIGHT * scale) / 2, scale, i == 2 ? GOLD : WHITE, values[i]);
            if (i < 2) rect(c, 177, y + 23, 125, 1, BORDER);
        }
    }
    service_connection(c, SCREEN_WAITING, link);
    if (c.bottom > 226) {
        char age[16] = "--";
        if (link->packet_age >= 0) snprintf(age, sizeof(age), "%uS AGO", (unsigned)link->packet_age);
        label(c, 12, 227, 1, MUTED, "LAST GSI");
        label(c, 309 - (int)strlen(age) * DISPLAY_GLYPH_ADVANCE, 227, 1,
            link->packet_age >= 0 ? WHITE : MUTED, age);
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
        } else if ((screen == SCREEN_MATCH || screen == SCREEN_LAST_FRAME) &&
            (match->phase == MATCH_PRE_GAME || match->phase == MATCH_LIVE)) {
            match_header(canvas, match, signals ? signals->lead_flash : TEAM_UNKNOWN);
            if (match->phase == MATCH_LIVE && match->alive == 0) death_panel(canvas, match);
            else hero_panel(canvas, match, signals);
            action_slots(canvas, match->abilities, GSI_ABILITY_SLOTS, false, signals);
            farm_stats(canvas, match, signals);
            rect(canvas, 8, 122, 304, 1, BORDER);
            action_slots(canvas, match->items, GSI_ITEM_SLOTS, true, signals);
            rect(canvas, 117, 128, 1, 61, BORDER);
            teleport_slot(canvas, match, signals);
            storage_hints(canvas, match);
            buyback(canvas, match);
            match_economy(canvas, match);
            match_strip(canvas, screen, match, link, signals);
        } else if (screen == SCREEN_WAITING && match->phase == MATCH_FINISHED) {
            last_match_screen(canvas, link, match);
        } else if (screen == SCREEN_BOOT) {
            startup_screen(canvas);
        } else if (screen == SCREEN_SETUP) {
            recovery_screen(canvas, link);
        } else if (screen == SCREEN_MATCH && match->phase == MATCH_DRAFT) {
            draft_screen(canvas, link);
        } else if (screen != SCREEN_BLANK) {
            diagnostic_screen(canvas, screen, link, match->phase);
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

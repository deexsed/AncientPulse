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

static void summary_header(canvas_t c, const match_t *match)
{
    if (c.top >= 41) return;
    int radiant = match->team == TEAM_RADIANT && match->radiant_score == GSI_UNKNOWN ?
        match->team_score : match->radiant_score;
    int dire = match->team == TEAM_DIRE && match->dire_score == GSI_UNKNOWN ?
        match->team_score : match->dire_score;
    score(c, 8, "RADIANT", radiant, GREEN, match->team == TEAM_RADIANT);
    score(c, 224, "DIRE", dire, RED, match->team == TEAM_DIRE);
    char clock[16];
    time_label(clock, match->clock);
    centered(c, 160, 6, fitted_scale(clock, 128, 3), WHITE, clock);
    const char *result = match->winner == TEAM_RADIANT ? "RADIANT WINS" :
        match->winner == TEAM_DIRE ? "DIRE WINS" : "MATCH COMPLETE";
    centered(c, 160, 32, 1, GOLD, result);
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

static void match_header(canvas_t c, const match_t *match)
{
    if (c.top >= 30) return;
    int radiant = match->team == TEAM_RADIANT && match->radiant_score == GSI_UNKNOWN ?
        match->team_score : match->radiant_score;
    int dire = match->team == TEAM_DIRE && match->dire_score == GSI_UNKNOWN ?
        match->team_score : match->dire_score;
    char number[12];
    count_label(number, radiant);
    header_value(c, 25, 34, "RAD", number, GREEN);
    count_label(number, dire);
    header_value(c, 295, 34, "DIRE", number, RED);
    char k[8], d[8], a[8], kda[27];
    count_label(k, match->kills);
    count_label(d, match->deaths);
    count_label(a, match->assists);
    snprintf(kda, sizeof(kda), "%s/%s/%s", k, d, a);
    if (strlen(kda) > 11) snprintf(kda, sizeof(kda), "%s/%s/%s",
        match->kills > 99 ? "99+" : k, match->deaths > 99 ? "99+" : d,
        match->assists > 99 ? "99+" : a);
    header_value(c, 76, 65, "K/D/A", kda, WHITE);
    if (match->gold >= 0) snprintf(number, sizeof(number), "%u", (unsigned)match->gold);
    else strcpy(number, "-");
    header_value(c, 246, 62, "GOLD", number, GOLD);

    char clock[16];
    if (match->clock >= 3600) {
        unsigned seconds = (unsigned)match->clock;
        snprintf(clock, sizeof(clock), "%u:%02u:%02u", seconds / 3600, seconds / 60 % 60, seconds % 60);
    } else {
        time_label(clock, match->clock);
    }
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

static void small_sprite(canvas_t c, int x, int y, int width, int height, const icon_t *icon)
{
    int first = c.top > y ? c.top - y : 0;
    int last = c.bottom < y + height ? c.bottom - y : height;
    for (int row = first; row < last; ++row) {
        for (int col = 0; col < width; ++col) {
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
    if (portrait) small_sprite(c, 8, 37, 36, 27, &hero);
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
    const int values[] = {match->net_worth, match->gpm, match->xpm};
    const int centers[] = {188, 239, 289};
    const char *const names[] = {"NET", "GPM", "XPM"};
    for (int i = 0; i < 3; ++i) {
        char value[8];
        compact(value, values[i]);
        centered(c, centers[i], 168, 1, MUTED, names[i]);
        centered(c, centers[i], 178, fitted_scale(value, 46, 2), WHITE, value);
    }
}

static void summary(canvas_t c, const match_t *match, const match_signals_t *signals)
{
    summary_header(c, match);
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
    const bool comparison = signals &&
        (signals->comparison.gpm != GSI_UNKNOWN || signals->comparison.lh_at_10 != GSI_UNKNOWN);
    farm_chart(c, 109, 169, 193, comparison ? 48 : 55, signals ? signals->farm : NULL);
    if (comparison) {
        rect(c, 14, 220, 292, 1, BORDER);
        label(c, 15, 225, 1, MUTED, "VS LAST");
        if (signals->comparison.gpm != GSI_UNKNOWN) {
            char delta[20];
            snprintf(delta, sizeof(delta), "GPM %+d", signals->comparison.gpm);
            centered(c, 127, 225, 1, signals->comparison.gpm < 0 ? RED : GREEN, delta);
        }
        if (signals->comparison.lh_at_10 != GSI_UNKNOWN) {
            char delta[24];
            snprintf(delta, sizeof(delta), "LH AT 10 %+d", signals->comparison.lh_at_10);
            centered(c, 241, 225, 1, signals->comparison.lh_at_10 < 0 ? RED : GREEN, delta);
        }
    }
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

static void action_slots(canvas_t c, const action_t *actions, int count, bool items,
    const uint8_t *glow, uint8_t locks)
{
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
            skill_levels(c, center, y + 34, action);
        }
        if (ready) {
            rect(c, center - 9, y + height - 1, 18, 1, GREEN);
        }
    }
}

static void teleport_slot(canvas_t c, const match_t *match, uint8_t glow, bool locked)
{
    if (c.bottom <= TP_Y || c.top >= TP_Y + ITEM_FRAME_HEIGHT) {
        return;
    }
    const action_t *tp = &match->teleport;
    bool present = tp->name[0] != '\0';
    key_action_t action = match_teleport_state(match);
    bool ready = action.state == KEY_READY;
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

static void live_farm_chart(canvas_t c, const match_t *match, const farm_minute_t *farm)
{
    char trend[24] = "GPM / LAST 5M";
    if (farm && farm[0].gpm >= 0 && farm[FARM_MINUTES - 1].gpm >= 0) {
        int change = farm[FARM_MINUTES - 1].gpm - farm[0].gpm;
        if (change >= -99999 && change <= 99999) snprintf(trend, sizeof(trend), "GPM %+d / 5M", change);
    }
    label(c, 8, 207, 1, MUTED, trend);
    key_action_t actions[KEY_ACTION_COUNT];
    match_key_actions(match, actions);
    const char *const storage[] = {"BAG", "STASH"};
    for (int key = KEY_BKB; key <= KEY_BLINK; ++key) {
        key_state_t state = actions[key].state;
        if (state == KEY_BAG || state == KEY_STASH) {
            char value[16];
            snprintf(value, sizeof(value), "%s %s", key == KEY_BKB ? "BKB" : "BLINK", storage[state - KEY_BAG]);
            label(c, 8, 217 + 9 * (key - KEY_BKB), 1, GOLD, value);
        }
    }
    if (!farm) return;
    int ceiling = gpm_ceiling(farm);
    for (int i = 0; i < FARM_MINUTES; ++i) {
        if (farm[i].gpm < 0) continue;
        int x = 113 + 40 * i;
        int height = 1 + farm[i].gpm * 16 / ceiling;
        if (i == FARM_MINUTES - 1) {
            if (height < 3) height = 3;
            rect(c, x, 223 - height, 27, 1, BLUE);
            rect(c, x, 222, 27, 1, BLUE);
            rect(c, x, 223 - height, 1, height, BLUE);
            rect(c, x + 26, 223 - height, 1, height, BLUE);
        } else {
            rect(c, x, 223 - height, 27, height, RGB(76, 113, 149));
        }
        char value[8];
        compact(value, farm[i].gpm);
        centered(c, x + 13, 226, 1, WHITE, value);
    }
}

static void event_item_details(canvas_t c, const match_notice_t *notice)
{
    label(c, 22, 211, 1, GOLD, "NEW ITEM");
    for (int i = 0; i < 2 && notice->items[i].icon; ++i) {
        const notice_item_t *item = &notice->items[i];
        int x = 98 + 84 * i;
        icon_t icon;
        if (icon_find(item->icon, &icon)) small_sprite(c, x, 206, 20, 17, &icon);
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

static void match_strip(canvas_t c, screen_t screen, const match_t *match,
    const dashboard_link_t *link, const match_signals_t *signals)
{
    if (c.bottom <= STRIP_Y) return;
    const char *status = NULL;
    const match_notice_t *notice = NULL;
    char text[48];
    uint16_t color = GOLD;
    bool both = false;
    if (screen == SCREEN_LAST_FRAME) {
        snprintf(text, sizeof(text), "GSI STALE / %dS", link->packet_age);
        status = text;
    } else if (match->paused) {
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
    } else if (signals && signals->notice.kind != NOTICE_NONE && signals->notice.kind != NOTICE_LOW_HP) {
        notice = &signals->notice;
        color = notice_text(notice, text);
        status = text;
    }
    if (!status) {
        rect(c, 8, STRIP_Y, 304, 1, BORDER);
        live_farm_chart(c, match, signals ? signals->farm : NULL);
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
    } else {
        int scale = fitted_scale(status, 280, 2);
        label(c, 22, STRIP_Y + (33 - 7 * scale) / 2, scale, color, status);
    }
}

static void last_match_card(canvas_t c, const match_t *match)
{
    bool known = match->team != TEAM_UNKNOWN && match->winner != TEAM_UNKNOWN;
    bool win = known && match->team == match->winner;
    centered(c, 160, 54, 1, MUTED, "LAST MATCH");
    centered(c, 160, 69, 3, !known ? WHITE : win ? GREEN : RED,
        !known ? "MATCH COMPLETE" : win ? "VICTORY" : "DEFEAT");
    centered(c, 160, 102, 2, WHITE, match->hero[0] ? match->hero : "HERO UNKNOWN");

    char clock[16], kills[8], deaths[8], assists[8], line[32];
    time_label(clock, match->clock);
    compact(kills, match->kills);
    compact(deaths, match->deaths);
    compact(assists, match->assists);
    snprintf(line, sizeof(line), "K/D/A %s/%s/%s", kills, deaths, assists);
    centered(c, 101, 132, 1, MUTED, line);
    snprintf(line, sizeof(line), "TIME %s", clock);
    centered(c, 237, 132, 1, MUTED, line);
}

static void waiting(canvas_t c, screen_t screen, const dashboard_link_t *link, const match_t *match)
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
    } else if (match->phase == MATCH_DRAFT) {
        message = "HERO SELECTION";
        detail = "WAITING FOR THE MATCH TO START";
    } else if (match->phase == MATCH_SPECTATOR) {
        message = "SPECTATOR MODE";
        detail = "JOIN AS A PLAYER TO SEE STATS";
    }

    label(c, 14, 17, 1, MUTED, "GSI TRACKER");
    rect(c, 14, 29, 292, 1, BORDER);
    rounded(c, 14, 43, 292, 116, SURFACE);
    rect(c, 15, 52, 2, 97, accent);
    if (screen == SCREEN_WAITING && match->phase == MATCH_FINISHED) {
        last_match_card(c, match);
    } else {
        centered(c, 160, 60, 3, WHITE, "DOTA 2");
        centered(c, 160, 106, 2, accent, message);
        centered(c, 160, 134, 1, MUTED, detail);
    }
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
        } else if ((screen == SCREEN_MATCH || screen == SCREEN_LAST_FRAME) &&
            (match->phase == MATCH_PRE_GAME || match->phase == MATCH_LIVE)) {
            match_header(canvas, match);
            if (match->phase == MATCH_LIVE && match->alive == 0) death_panel(canvas, match);
            else hero_panel(canvas, match, signals);
            action_slots(canvas, match->abilities, GSI_ABILITY_SLOTS, false,
                signals ? signals->ability_glow : NULL, signals ? signals->skill_locks : 0);
            farm_stats(canvas, match, signals);
            rect(canvas, 8, 122, 304, 1, BORDER);
            action_slots(canvas, match->items, GSI_ITEM_SLOTS, true,
                signals ? signals->item_glow : NULL, signals ? signals->item_locks : 0);
            rect(canvas, 117, 128, 1, 61, BORDER);
            teleport_slot(canvas, match, signals ? signals->teleport_glow : 0, signals && signals->teleport_lock);
            buyback(canvas, match);
            match_economy(canvas, match);
            match_strip(canvas, screen, match, link, signals);
        } else if (screen != SCREEN_BLANK) {
            waiting(canvas, screen, link, match);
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

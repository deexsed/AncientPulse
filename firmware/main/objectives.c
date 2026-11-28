#include "objectives.h"

// Standard Dota 7.42 rules. An event and map.game_time use the same clock.
enum {
    ROSHAN_BASE = 8 * 60, ROSHAN_STEP = 60, ROSHAN_MIN = 5 * 60, ROSHAN_RANDOM = 3 * 60,
    AEGIS_DURATION = 5 * 60, TORMENTOR_FIRST = 15 * 60, TORMENTOR_RESPAWN = 10 * 60,
    RIVER_INTERVAL = 2 * 60, BOUNTY_INTERVAL = 4 * 60, LOTUS_INTERVAL = 3 * 60,
};

static void remember_roshan(int times[3], int time)
{
    for (int i = 0; i < 3; ++i) {
        if (times[i] == time) return;
        if (time > times[i]) {
            const int older = times[i];
            times[i] = time;
            time = older;
            if (time == 0) return;
        }
    }
}

void objectives_accept(objective_history_t *history, const match_t *match, bool interrupted)
{
    if (match->phase != MATCH_PRE_GAME && match->phase != MATCH_LIVE) return;
    if (interrupted) history->from_start = false;
    if (match->clock >= -86400 && match->clock <= 0) history->from_start = true;
    const objective_feed_t *feed = &match->objectives;
    if (feed->game_time < 0) return;
    for (int i = 0; i < feed->event_count; ++i) {
        const objective_event_t event = feed->events[i];
        if (event.game_time < 0 || event.game_time > feed->game_time) continue;
        const int time = event.game_time + 1;
        switch (event.kind) {
        case OBJECTIVE_ROSHAN_KILLED: remember_roshan(history->roshan, time); break;
        case OBJECTIVE_AEGIS_PICKED_UP:
            if (time > history->aegis_pickup) history->aegis_pickup = time;
            break;
        case OBJECTIVE_AEGIS_DENIED:
            if (time > history->aegis_end) history->aegis_end = time;
            break;
        case OBJECTIVE_TORMENTOR_KILLED:
            if (time > history->tormentor) history->tormentor = time;
            break;
        default: break;
        }
    }
}

static objective_timer_t countdown(int seconds)
{
    return (objective_timer_t){.kind = TIMER_COUNTDOWN, .seconds = seconds};
}

static objective_timer_t roshan_timer(const objective_history_t *history, const objective_feed_t *feed)
{
    if (feed->roshan == OBJECTIVE_STATE_ALIVE) return (objective_timer_t){.kind = TIMER_ALIVE};
    if (feed->roshan_seconds >= 0 && feed->roshan == OBJECTIVE_STATE_COUNTDOWN)
        return countdown(feed->roshan_seconds);
    if (feed->roshan_seconds >= 0 && feed->roshan == OBJECTIVE_STATE_WINDOW)
        return (objective_timer_t){.kind = TIMER_WINDOW, .seconds = feed->roshan_seconds};
    if (!feed->standard_schedule || !history->roshan[0] || feed->game_time < 0)
        return (objective_timer_t){0};

    const int count = (history->roshan[0] != 0) + (history->roshan[1] != 0) + (history->roshan[2] != 0);
    const int elapsed = feed->game_time - history->roshan[0] + 1;
    if (elapsed < 0) return (objective_timer_t){0};
    const int base = ROSHAN_BASE - ROSHAN_STEP * count;
    const int first = (history->from_start ? base : ROSHAN_MIN) - elapsed;
    const int limit = base + ROSHAN_RANDOM - elapsed;
    if (limit < 0) return (objective_timer_t){.kind = TIMER_CHECK};
    if (first <= 0) return (objective_timer_t){.kind = TIMER_WINDOW, .seconds = limit};
    return (objective_timer_t){TIMER_RANGE, first, limit};
}

static objective_timer_t aegis_timer(const objective_history_t *history, const objective_feed_t *feed)
{
    if (history->aegis_end && history->aegis_end >= history->aegis_pickup &&
        history->aegis_end >= history->roshan[0]) return (objective_timer_t){0};
    if (feed->roshan == OBJECTIVE_STATE_AEGIS && feed->roshan_seconds >= 0)
        return countdown(feed->roshan_seconds);
    if (!feed->standard_schedule || !history->aegis_pickup || history->aegis_pickup < history->roshan[0] ||
        feed->game_time < history->aegis_pickup - 1) return (objective_timer_t){0};
    const int left = AEGIS_DURATION - (feed->game_time - history->aegis_pickup + 1);
    return left > 0 ? (objective_timer_t){.kind = TIMER_MAXIMUM, .seconds = left} : (objective_timer_t){0};
}

static objective_timer_t tormentor_timer(const objective_history_t *history, const match_t *match)
{
    const objective_feed_t *feed = &match->objectives;
    if (feed->tormentor == OBJECTIVE_STATE_ALIVE) return (objective_timer_t){.kind = TIMER_ALIVE};
    if (feed->tormentor == OBJECTIVE_STATE_COUNTDOWN && feed->tormentor_seconds >= 0)
        return countdown(feed->tormentor_seconds);
    if (!feed->standard_schedule) return (objective_timer_t){0};
    if (history->tormentor && feed->game_time >= history->tormentor - 1) {
        const int left = TORMENTOR_RESPAWN - (feed->game_time - history->tormentor + 1);
        if (left >= 0) return countdown(left);
    }
    if (match->clock <= TORMENTOR_FIRST) return countdown(TORMENTOR_FIRST - match->clock);
    return (objective_timer_t){.kind = TIMER_CHECK};
}

static int scheduled(int clock, int period, int first)
{
    if (clock <= first) return first - clock;
    const int elapsed = (clock - first) % period;
    return elapsed ? period - elapsed : 0;
}

objective_view_t objectives_view(const objective_history_t *history, const match_t *match)
{
    objective_view_t view = {0};
    if (match->phase != MATCH_LIVE || match->paused || match->clock < 0) return view;
    const objective_feed_t *feed = &match->objectives;
    view.roshan = roshan_timer(history, feed);
    view.aegis = aegis_timer(history, feed);
    view.tormentor = tormentor_timer(history, match);
    if (feed->standard_schedule) {
        view.water = match->clock <= 4 * 60;
        view.river = countdown(scheduled(match->clock, RIVER_INTERVAL, RIVER_INTERVAL));
        view.bounty = countdown(scheduled(match->clock, BOUNTY_INTERVAL, 0));
        view.lotus = countdown(scheduled(match->clock, LOTUS_INTERVAL, LOTUS_INTERVAL));
    }
    view.show = feed->standard_schedule || view.roshan.kind || view.aegis.kind || view.tormentor.kind;
    return view;
}

#include <string.h>
#include <inttypes.h>
#include <stdio.h>

#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "nvs.h"
#include "sdkconfig.h"

#include "dashboard.h"
#include "panel.h"
#include "transport.h"

typedef struct {
    int64_t received_at;
    match_t match;
} update_t;

static QueueHandle_t latest;
static SemaphoreHandle_t receive_lock;

static esp_err_t load_hero_history(nvs_handle_t archive, uint32_t hero, hero_history_t *history)
{
    *history = (hero_history_t){.best_gpm = GSI_UNKNOWN, .best_lh_at_10 = GSI_UNKNOWN};
    char key[9];
    snprintf(key, sizeof(key), "%08" PRIX32, hero);
    size_t length = sizeof(*history);
    esp_err_t error = nvs_get_blob(archive, key, history, &length);
    if (error == ESP_ERR_NVS_NOT_FOUND) return ESP_OK;
    if (error != ESP_OK) return error;
    if (length == sizeof(history->last)) {
        // Records from the earlier firmware contain only the last match.
        history->best_gpm = history->last.gpm;
        history->best_lh_at_10 = history->last.lh_at_10;
    } else if (length != sizeof(*history)) {
        return ESP_ERR_INVALID_SIZE;
    }
    return ESP_OK;
}

static void archive_match(nvs_handle_t archive, match_view_t *view, uint64_t *attempted,
    hero_history_t *history)
{
    match_record_t current;
    if (!match_view_record(view, &current) || *attempted == current.match_id ||
        history->last.match_id >= current.match_id) return;
    *attempted = current.match_id;

    char key[9];
    snprintf(key, sizeof(key), "%08" PRIX32, view->last.hero_icon);
    hero_history_t next = *history;
    view->comparison = match_record_compare(&current, &history->last);
    const uint8_t records = match_history_update(&next, current);
    esp_err_t error = nvs_set_blob(archive, key, &next, sizeof(next));
    if (error == ESP_OK) error = nvs_commit(archive);
    if (error == ESP_OK) {
        *history = next;
        view->records = records;
    } else {
        ESP_LOGW("tracker", "Could not save match record: %s", esp_err_to_name(error));
    }
}

gsi_result_t transport_publish(char *body, size_t length, gsi_source_t source)
{
    body[length] = '\0';
    update_t update = {0};
    xSemaphoreTake(receive_lock, portMAX_DELAY);
    const device_settings_t settings = device_settings_get();
    gsi_result_t result = gsi_parse(body, length, settings.token, &update.match);
    if (result == GSI_OK) {
        int64_t now = esp_timer_get_time();
        device_activity_record(source, now);
        if (update.match.phase != MATCH_IDLE) {
            update.received_at = now;
        }
        xQueueOverwrite(latest, &update);
    }
    xSemaphoreGive(receive_lock);
    return result;
}

void app_main(void)
{
    esp_ota_img_states_t image_state;
    bool pending_update = esp_ota_get_state_partition(esp_ota_get_running_partition(), &image_state) == ESP_OK &&
        image_state == ESP_OTA_IMG_PENDING_VERIFY;
    static const match_t empty = {0};
    dashboard_link_t previous_link = {.packet_age = -1};
    screen_t previous_screen = SCREEN_BOOT;
    ESP_ERROR_CHECK(panel_init());
    ESP_ERROR_CHECK(dashboard_draw(previous_screen, &previous_link, &empty, NULL));
    ESP_ERROR_CHECK(panel_show());
    ESP_ERROR_CHECK(device_settings_init());
    nvs_handle_t archive;
    const bool archive_available = nvs_open("hero_records_v1", NVS_READWRITE, &archive) == ESP_OK;
    uint64_t archive_attempted = 0;
    uint32_t archive_hero = 0;
    bool history_loaded = false;
    hero_history_t history;

    latest = xQueueCreate(1, sizeof(update_t));
    receive_lock = xSemaphoreCreateMutex();
    ESP_ERROR_CHECK(latest && receive_lock ? ESP_OK : ESP_ERR_NO_MEM);
#ifdef CONFIG_TRACKER_HAS_WIFI
    esp_err_t wifi_error = transport_wifi_start();
    if (pending_update && wifi_error != ESP_OK) {
        ESP_ERROR_CHECK(esp_ota_mark_app_invalid_rollback_and_reboot());
    }
#ifdef CONFIG_TRACKER_HAS_USB
    if (wifi_error != ESP_OK) {
        ESP_LOGW("tracker", "Could not start Wi-Fi: %s", esp_err_to_name(wifi_error));
    }
#else
    ESP_ERROR_CHECK(wifi_error);
#endif
#endif
#ifdef CONFIG_TRACKER_HAS_USB
    ESP_ERROR_CHECK(transport_usb_start());
#endif
    if (pending_update) {
        ESP_ERROR_CHECK(esp_ota_mark_app_valid_cancel_rollback());
    }

    static update_t update;
    static match_t previous_match;
    static match_view_t view;
    match_view_init(&view);
    match_signals_t previous_signals = {0};
    int64_t last_activity = esp_timer_get_time();
    while (true) {
        int wait_ms = previous_signals.animating ? 33 : 250;
        bool received = xQueueReceive(latest, &update, pdMS_TO_TICKS(wait_ms)) == pdTRUE;
        int64_t now = esp_timer_get_time();
        const device_settings_t settings = device_settings_get();
        match_view_notice_policy(&view, settings.hp_low, settings.notice_mask);
        if (received) {
            match_view_hold_pause(&view, &update.match, update.received_at);
            match_view_accept(&view, &update.match, update.received_at);
            if (archive_available && view.last.hero_icon && archive_hero != view.last.hero_icon) {
                archive_hero = view.last.hero_icon;
                esp_err_t error = load_hero_history(archive, archive_hero, &history);
                history_loaded = error == ESP_OK;
                if (!history_loaded) ESP_LOGW("tracker", "Could not read match record: %s", esp_err_to_name(error));
            }
            if (history_loaded && update.match.phase == MATCH_FINISHED) {
                archive_match(archive, &view, &archive_attempted, &history);
            }
            if (update.received_at != 0 &&
                (update.match.phase != MATCH_FINISHED || view.finished_at == update.received_at)) {
                last_activity = update.received_at;
            }
        }
        match_view_tick(&view, now);
        screen_t screen;
        dashboard_link_t link = {.packet_age = -1};
#ifdef CONFIG_TRACKER_HAS_USB
        link.usb = transport_usb_connected();
#endif
#ifdef CONFIG_TRACKER_HAS_WIFI
        link.wifi_available = wifi_error == ESP_OK;
        link.wifi_configured = settings.ssid[0] != '\0';
        if (link.wifi_available) {
            transport_wifi_poll(now);
            transport_wifi_address(link.ip);
            if (transport_wifi_setup(link.ap_name, link.ap_key)) {
                transport_wifi_setup_address(link.ap_ip);
            }
        }
#endif
        device_activity_t activity = device_activity_get();
        link.source = activity.source;
        if (activity.last_packet_us != 0 && now >= activity.last_packet_us) {
            int64_t age = (now - activity.last_packet_us) / 1000000;
            link.packet_age = age > 999 ? 999 : (int)age;
        }
        if (update.received_at == 0 || update.match.phase == MATCH_FINISHED) {
            screen = link.usb || link.ip[0] ? SCREEN_WAITING :
                link.ap_name[0] ? SCREEN_SETUP : SCREEN_WIFI;
        } else {
            const int64_t age_us = now - update.received_at;
            const match_feed_t feed = match_feed_state(age_us);
            const bool playing = update.match.phase == MATCH_LIVE || update.match.phase == MATCH_PRE_GAME;
            screen = feed == MATCH_FEED_LOST ? SCREEN_STALE :
                feed == MATCH_FEED_STALE && playing ? SCREEN_LAST_FRAME : SCREEN_MATCH;
            if (screen == SCREEN_LAST_FRAME) link.packet_age = (int)(age_us / 1000000);
        }
        bool show_summary = match_view_summary_active(&view, now);
        if (show_summary) {
            screen = SCREEN_MATCH;
        }
        if (screen != SCREEN_SETUP && now - last_activity >= settings.idle_seconds * INT64_C(1000000)) {
            screen = SCREEN_BLANK;
        }
        const bool has_frame = screen == SCREEN_MATCH || screen == SCREEN_LAST_FRAME;
        const match_t *last_summary = screen == SCREEN_WAITING ? match_view_last_summary(&view) : NULL;
        const match_t *match = has_frame ? (show_summary ? &view.last : &update.match) :
            last_summary ? last_summary : &empty;
        match_signals_t signals = {0};
        if (has_frame) {
            signals = match_view_signals(&view, now);
            if (screen == SCREEN_MATCH && history_loaded) match_view_live_comparison(&view, &history, now, &signals);
            if (screen == SCREEN_LAST_FRAME) {
                signals.notice = (match_notice_t){0};
                signals.fight = (fight_delta_t){0};
                memset(signals.fight_ready_icons, 0, sizeof(signals.fight_ready_icons));
                memset(signals.skill_levels, 0, sizeof(signals.skill_levels));
                signals.lead_flash = TEAM_UNKNOWN;
                signals.hp_glow = 0;
                signals.teleport_glow = 0;
                signals.buyback_ready_hint = false;
                signals.teleport_empty_hint = false;
                signals.respawn_hint = false;
                signals.hp_trail_opacity = 0;
                signals.hp_trail_from = 0;
                signals.hp_lost = 0;
                memset(signals.ability_glow, 0, sizeof(signals.ability_glow));
                memset(signals.item_glow, 0, sizeof(signals.item_glow));
                signals.animating = false;
            }
        }
        if (screen != previous_screen ||
            (screen != SCREEN_MATCH && screen != SCREEN_BLANK &&
             memcmp(&link, &previous_link, sizeof(link)) != 0) ||
            ((has_frame || last_summary) && (memcmp(match, &previous_match, sizeof(*match)) != 0 ||
             memcmp(&signals, &previous_signals, sizeof(signals)) != 0))) {
            ESP_ERROR_CHECK(dashboard_draw(screen, &link, match, &signals));
            previous_screen = screen;
            memcpy(&previous_match, match, sizeof(previous_match));
            previous_link = link;
        }
        previous_signals = signals;
    }
}

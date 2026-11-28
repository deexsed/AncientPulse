#include <string.h>

#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "sdkconfig.h"

#include "dashboard.h"
#include "panel.h"
#include "transport.h"

static const int64_t STALE_US = 8000000;

typedef struct {
    int64_t received_at;
    match_t match;
} update_t;

static QueueHandle_t latest;
static SemaphoreHandle_t receive_lock;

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
            match_view_accept(&view, &update.match, update.received_at);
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
        transport_wifi_poll(now);
        transport_wifi_address(link.ip);
        transport_wifi_setup(link.ap_name, link.ap_key);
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
        } else if (now - update.received_at >= STALE_US) {
            screen = SCREEN_STALE;
        } else {
            screen = SCREEN_MATCH;
        }
        bool show_summary = match_view_summary_active(&view, now);
        if (show_summary) {
            screen = SCREEN_MATCH;
        }
        if (screen != SCREEN_SETUP && now - last_activity >= settings.idle_seconds * INT64_C(1000000)) {
            screen = SCREEN_BLANK;
        }
        const match_t *match = screen == SCREEN_MATCH ? (show_summary ? &view.last : &update.match) : &empty;
        match_signals_t signals = {0};
        if (screen == SCREEN_MATCH) {
            signals = match_view_signals(&view, now);
        }
        if (screen != previous_screen ||
            (screen != SCREEN_MATCH && screen != SCREEN_BLANK &&
             memcmp(&link, &previous_link, sizeof(link)) != 0) ||
            (screen == SCREEN_MATCH && (memcmp(match, &previous_match, sizeof(*match)) != 0 ||
             memcmp(&signals, &previous_signals, sizeof(signals)) != 0))) {
            ESP_ERROR_CHECK(dashboard_draw(screen, &link, match, &signals));
            previous_screen = screen;
            memcpy(&previous_match, match, sizeof(previous_match));
            previous_link = link;
        }
        previous_signals = signals;
    }
}

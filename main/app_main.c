#include <string.h>

#include "esp_log.h"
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
static const int64_t SCREEN_IDLE_US = CONFIG_TRACKER_LCD_IDLE_SECONDS * INT64_C(1000000);

typedef struct {
    int64_t received_at;
    match_t match;
} update_t;

static QueueHandle_t latest;
static SemaphoreHandle_t receive_lock;

gsi_result_t transport_publish(char *body, size_t length)
{
    body[length] = '\0';
    update_t update = {0};
    xSemaphoreTake(receive_lock, portMAX_DELAY);
    gsi_result_t result = gsi_parse(body, length, CONFIG_TRACKER_GSI_TOKEN, &update.match);
    if (result == GSI_OK) {
        if (update.match.phase != MATCH_IDLE) {
            update.received_at = esp_timer_get_time();
        }
        xQueueOverwrite(latest, &update);
    }
    xSemaphoreGive(receive_lock);
    return result;
}

void app_main(void)
{
    const match_t empty = {0};
    bool configured = gsi_valid_token(CONFIG_TRACKER_GSI_TOKEN);
#ifdef CONFIG_TRACKER_HAS_WIFI
    bool wifi_configured = transport_wifi_configured();
#endif
#ifdef CONFIG_TRACKER_HAS_USB
    screen_t previous_screen = configured ? SCREEN_WAITING : SCREEN_SETUP;
#else
    configured = configured && wifi_configured;
    screen_t previous_screen = configured ? SCREEN_WIFI : SCREEN_SETUP;
#endif
    ESP_ERROR_CHECK(panel_init());
    ESP_ERROR_CHECK(dashboard_draw(previous_screen, "", &empty, NULL));
    ESP_ERROR_CHECK(panel_show());
    if (!configured) {
        ESP_LOGW("tracker", "Configure the GSI transport in menuconfig");
        vTaskDelay(pdMS_TO_TICKS(CONFIG_TRACKER_LCD_IDLE_SECONDS * 1000));
        ESP_ERROR_CHECK(dashboard_draw(SCREEN_BLANK, "", &empty, NULL));
        return;
    }

    latest = xQueueCreate(1, sizeof(update_t));
    receive_lock = xSemaphoreCreateMutex();
    ESP_ERROR_CHECK(latest && receive_lock ? ESP_OK : ESP_ERR_NO_MEM);
#ifdef CONFIG_TRACKER_HAS_WIFI
    if (wifi_configured) {
        esp_err_t wifi_error = transport_wifi_start();
#ifdef CONFIG_TRACKER_HAS_USB
        if (wifi_error != ESP_OK) {
            ESP_LOGW("tracker", "Could not start Wi-Fi: %s", esp_err_to_name(wifi_error));
        }
#else
        ESP_ERROR_CHECK(wifi_error);
#endif
    }
#endif
#ifdef CONFIG_TRACKER_HAS_USB
    ESP_ERROR_CHECK(transport_usb_start());
#endif

    update_t update = {0};
    char previous_address[16] = "";
    match_t previous_match = {0};
    static match_view_t view;
    match_view_init(&view);
    match_signals_t previous_signals = {0};
    int64_t last_activity = esp_timer_get_time();
    while (true) {
        int wait_ms = previous_signals.animating ? 33 : 250;
        bool received = xQueueReceive(latest, &update, pdMS_TO_TICKS(wait_ms)) == pdTRUE;
        int64_t now = esp_timer_get_time();
        if (received) {
            match_view_accept(&view, &update.match, update.received_at);
            if (update.received_at != 0 &&
                (update.match.phase != MATCH_FINISHED || view.finished_at == update.received_at)) {
                last_activity = update.received_at;
            }
        }
        match_view_tick(&view, now);
        screen_t screen;
        char address[16] = "";
#ifdef CONFIG_TRACKER_HAS_WIFI
        transport_wifi_poll(now);
        bool wifi_ready = transport_wifi_address(address);
#ifdef CONFIG_TRACKER_HAS_USB
        (void)wifi_ready;
#else
        if (!wifi_ready) {
            screen = SCREEN_WIFI;
            update.received_at = 0;
        } else
#endif
#endif
        if (update.received_at == 0 || update.match.phase == MATCH_FINISHED) {
            screen = SCREEN_WAITING;
        } else if (now - update.received_at >= STALE_US) {
            screen = SCREEN_STALE;
        } else {
            screen = SCREEN_MATCH;
        }
        bool show_summary = match_view_summary_active(&view, now);
        if (show_summary) {
            screen = SCREEN_MATCH;
        }
        if (now - last_activity >= SCREEN_IDLE_US) {
            screen = SCREEN_BLANK;
        }
        const match_t *match = screen == SCREEN_MATCH ? (show_summary ? &view.last : &update.match) : &empty;
        match_signals_t signals = {0};
        if (screen == SCREEN_MATCH) {
            signals = match_view_signals(&view, now);
        }
        if (screen != previous_screen || strcmp(address, previous_address) != 0 ||
            (screen == SCREEN_MATCH && (memcmp(match, &previous_match, sizeof(*match)) != 0 ||
             memcmp(&signals, &previous_signals, sizeof(signals)) != 0))) {
            ESP_ERROR_CHECK(dashboard_draw(screen, address, match, &signals));
            previous_screen = screen;
            memcpy(&previous_match, match, sizeof(previous_match));
            strcpy(previous_address, address);
        }
        previous_signals = signals;
    }
}

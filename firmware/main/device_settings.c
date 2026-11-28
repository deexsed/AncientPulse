#include "device_settings.h"

#include <stdio.h>
#include <string.h>
#include "cJSON.h"
#include "esp_random.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "nvs_flash.h"
#include "sdkconfig.h"
#include "gsi.h"

enum { SETTINGS_VERSION = 1, NOTICE_MASK = 126 };
static device_settings_t settings;
static device_activity_t activity;
static SemaphoreHandle_t lock;
static nvs_handle_t storage;
static esp_timer_handle_t restart_timer;

static void restart_callback(void *arg)
{
    esp_restart();
}

static void make_token(char token[65])
{
    uint8_t bytes[16];
    esp_fill_random(bytes, sizeof(bytes));
    for (unsigned i = 0; i < sizeof(bytes); ++i) {
        snprintf(token + i * 2, 3, "%02X", bytes[i]);
    }
}

static bool valid(const device_settings_t *data)
{
    return data->version == SETTINGS_VERSION &&
        memchr(data->ssid, 0, sizeof(data->ssid)) && memchr(data->password, 0, sizeof(data->password)) &&
        memchr(data->token, 0, sizeof(data->token)) && gsi_valid_token(data->token) &&
        data->idle_seconds >= 15 && data->idle_seconds <= 3600 &&
        data->hp_low >= 5 && data->hp_low <= 75 && !(data->notice_mask & ~NOTICE_MASK) &&
        (!data->ssid[0] || strlen(data->password) >= 8);
}

esp_err_t device_settings_init(void)
{
    esp_err_t err = nvs_flash_init();
    if (err != ESP_OK) {
        return err;
    }
    lock = xSemaphoreCreateMutex();
    if (!lock) {
        return ESP_ERR_NO_MEM;
    }
    err = nvs_open("tracker", NVS_READWRITE, &storage);
    if (err != ESP_OK) {
        return err;
    }
    size_t size = sizeof(settings);
    if (nvs_get_blob(storage, "preferences", &settings, &size) != ESP_OK ||
        size != sizeof(settings) || !valid(&settings)) {
        settings = (device_settings_t){
            .version = SETTINGS_VERSION, .notice_mask = NOTICE_MASK,
            .idle_seconds = CONFIG_TRACKER_LCD_IDLE_SECONDS, .hp_low = 25,
        };
#ifdef CONFIG_TRACKER_HAS_WIFI
        if (strlen(CONFIG_TRACKER_WIFI_SSID) < sizeof(settings.ssid) &&
            strlen(CONFIG_TRACKER_WIFI_PASSWORD) >= 8 &&
            strlen(CONFIG_TRACKER_WIFI_PASSWORD) < sizeof(settings.password)) {
            strcpy(settings.ssid, CONFIG_TRACKER_WIFI_SSID);
            strcpy(settings.password, CONFIG_TRACKER_WIFI_PASSWORD);
        }
#endif
        if (gsi_valid_token(CONFIG_TRACKER_GSI_TOKEN)) {
            strcpy(settings.token, CONFIG_TRACKER_GSI_TOKEN);
        } else {
            make_token(settings.token);
        }
        err = nvs_set_blob(storage, "preferences", &settings, sizeof(settings));
        if (err != ESP_OK || (err = nvs_commit(storage)) != ESP_OK) {
            return err;
        }
    }
    const esp_timer_create_args_t timer = {.callback = restart_callback, .name = "settings_restart"};
    return esp_timer_create(&timer, &restart_timer);
}

device_settings_t device_settings_get(void)
{
    xSemaphoreTake(lock, portMAX_DELAY);
    device_settings_t current = settings;
    xSemaphoreGive(lock);
    return current;
}

bool device_settings_authorized(const char *token)
{
    if (!gsi_valid_token(token)) {
        return false;
    }
    device_settings_t current = device_settings_get();
    return strcmp(current.token, token) == 0;
}

int device_settings_json(char *out, size_t capacity)
{
    device_settings_t current = device_settings_get();
    cJSON *json = cJSON_CreateObject();
    if (!json) {
        return -1;
    }
    cJSON_AddStringToObject(json, "ssid", current.ssid);
    cJSON_AddNumberToObject(json, "idle", current.idle_seconds);
    cJSON_AddNumberToObject(json, "hp", current.hp_low);
    cJSON_AddNumberToObject(json, "notices", current.notice_mask);
    bool ok = cJSON_PrintPreallocated(json, out, (int)capacity, false);
    cJSON_Delete(json);
    return ok ? (int)strlen(out) : -1;
}

static bool apply_text(const cJSON *json, const char *key, char *out, size_t capacity)
{
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(json, key);
    if (!item) {
        return true;
    }
    const char *value = cJSON_GetStringValue(item);
    if (!value || strlen(value) >= capacity) {
        return false;
    }
    memset(out, 0, capacity);
    strcpy(out, value);
    return true;
}

static int apply_int(const cJSON *json, const char *key, int before, int minimum, int maximum)
{
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(json, key);
    if (!item) {
        return before;
    }
    double value = cJSON_GetNumberValue(item);
    return value >= minimum && value <= maximum && value == (int)value ? (int)value : -1;
}

esp_err_t device_settings_apply(const char *json, size_t length, bool *restart)
{
    if (length == 0 || length > 768 || !gsi_json_shape_valid(json, length)) {
        return ESP_ERR_INVALID_ARG;
    }
    cJSON *input = cJSON_ParseWithLengthOpts(json, length + 1, NULL, true);
    xSemaphoreTake(lock, portMAX_DELAY);
    const device_settings_t current = settings;
    device_settings_t next = current;
    bool ok = cJSON_IsObject(input) &&
        apply_text(input, "ssid", next.ssid, sizeof(next.ssid)) &&
        apply_text(input, "password", next.password, sizeof(next.password)) &&
        apply_text(input, "token", next.token, sizeof(next.token));
    next.idle_seconds = apply_int(input, "idle", next.idle_seconds, 15, 3600);
    next.hp_low = apply_int(input, "hp", next.hp_low, 5, 75);
    next.notice_mask = apply_int(input, "notices", next.notice_mask, 0, NOTICE_MASK);
    cJSON_Delete(input);
    if (!ok || !valid(&next)) {
        xSemaphoreGive(lock);
        return ESP_ERR_INVALID_ARG;
    }
    *restart = strcmp(current.ssid, next.ssid) != 0 ||
        strcmp(current.password, next.password) != 0;
    if (memcmp(&current, &next, sizeof(next)) == 0) {
        xSemaphoreGive(lock);
        return ESP_OK;
    }
    esp_err_t err = nvs_set_blob(storage, "preferences", &next, sizeof(next));
    if (err == ESP_OK && (err = nvs_commit(storage)) == ESP_OK) {
        settings = next;
    }
    xSemaphoreGive(lock);
    return err;
}

void device_restart_soon(void)
{
    esp_timer_start_once(restart_timer, 700000);
}

void device_activity_record(gsi_source_t source, int64_t now)
{
    xSemaphoreTake(lock, portMAX_DELAY);
    activity = (device_activity_t){source, now};
    xSemaphoreGive(lock);
}

device_activity_t device_activity_get(void)
{
    xSemaphoreTake(lock, portMAX_DELAY);
    device_activity_t current = activity;
    xSemaphoreGive(lock);
    return current;
}

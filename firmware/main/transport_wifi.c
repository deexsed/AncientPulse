#include "transport.h"

#include <stdio.h>
#include <string.h>
#include "esp_check.h"
#include "esp_event.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_random.h"
#include "esp_wifi.h"
#include "freertos/event_groups.h"
#include "device_http.h"

enum { WIFI_ONLINE = BIT0, WIFI_RETRY = BIT1, WIFI_SETUP = BIT2 };
static const char *TAG = "wifi";
static EventGroupHandle_t network;
static esp_netif_t *station, *access_point;
static int64_t next_attempt, offline_since;
static bool has_ssid;
static char ap_name[20], ap_key[13];

static void network_event(void *ctx, esp_event_base_t base, int32_t id, void *data)
{
    if (base == WIFI_EVENT) {
        if (id == WIFI_EVENT_STA_DISCONNECTED) {
            xEventGroupClearBits(network, WIFI_ONLINE);
        }
        if (id == WIFI_EVENT_STA_START || id == WIFI_EVENT_STA_DISCONNECTED) {
            xEventGroupSetBits(network, WIFI_RETRY);
        }
    } else if (id == IP_EVENT_STA_GOT_IP) {
        xEventGroupClearBits(network, WIFI_RETRY);
        xEventGroupSetBits(network, WIFI_ONLINE);
    } else if (id == IP_EVENT_STA_LOST_IP) {
        xEventGroupClearBits(network, WIFI_ONLINE);
    }
}

static esp_err_t enable_setup(void)
{
    wifi_config_t ap = {.ap = {
        .max_connection = 2, .authmode = WIFI_AUTH_WPA2_PSK, .channel = 1,
    }};
    memcpy(ap.ap.ssid, ap_name, strlen(ap_name));
    memcpy(ap.ap.password, ap_key, strlen(ap_key));
    ESP_RETURN_ON_ERROR(esp_wifi_set_mode(WIFI_MODE_APSTA), TAG, "enable recovery AP");
    ESP_RETURN_ON_ERROR(esp_wifi_set_config(WIFI_IF_AP, &ap), TAG, "set recovery AP");
    xEventGroupSetBits(network, WIFI_SETUP);
    return ESP_OK;
}

esp_err_t transport_wifi_start(void)
{
    network = xEventGroupCreate();
    ESP_RETURN_ON_FALSE(network, ESP_ERR_NO_MEM, TAG, "event group");
    ESP_RETURN_ON_ERROR(esp_netif_init(), TAG, "netif");
    ESP_RETURN_ON_ERROR(esp_event_loop_create_default(), TAG, "event loop");
    station = esp_netif_create_default_wifi_sta();
    access_point = esp_netif_create_default_wifi_ap();
    ESP_RETURN_ON_FALSE(station && access_point, ESP_ERR_NO_MEM, TAG, "interfaces");
    const device_settings_t current = device_settings_get();
    has_ssid = current.ssid[0] != 0;
    uint8_t mac[6];
    ESP_RETURN_ON_ERROR(esp_read_mac(mac, ESP_MAC_WIFI_STA), TAG, "MAC");
    snprintf(ap_name, sizeof(ap_name), "GSISTAT-%02X%02X", mac[4], mac[5]);
    wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    ESP_RETURN_ON_ERROR(esp_wifi_init(&init), TAG, "driver");
    ESP_RETURN_ON_ERROR(esp_wifi_set_storage(WIFI_STORAGE_RAM), TAG, "driver storage");
    ESP_RETURN_ON_ERROR(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, network_event, NULL),
        TAG, "Wi-Fi events");
    ESP_RETURN_ON_ERROR(esp_event_handler_register(IP_EVENT, ESP_EVENT_ANY_ID, network_event, NULL),
        TAG, "IP events");
    ESP_RETURN_ON_ERROR(esp_wifi_set_mode(WIFI_MODE_STA), TAG, "station mode");
    if (has_ssid) {
        wifi_config_t wifi = {.sta = {
            .threshold.authmode = WIFI_AUTH_WPA2_PSK, .pmf_cfg.capable = true,
        }};
        memcpy(wifi.sta.ssid, current.ssid, strlen(current.ssid));
        memcpy(wifi.sta.password, current.password, strlen(current.password));
        ESP_RETURN_ON_ERROR(esp_wifi_set_config(WIFI_IF_STA, &wifi), TAG, "station credentials");
    }
    ESP_RETURN_ON_ERROR(esp_wifi_start(), TAG, "start driver");
    snprintf(ap_key, sizeof(ap_key), "%08lX%04lX",
        (unsigned long)esp_random(), (unsigned long)(esp_random() & 0xffff));
    ESP_RETURN_ON_ERROR(device_http_start(), TAG, "HTTP service");
    return device_discovery_start();
}

void transport_wifi_poll(int64_t now)
{
    if (!network || !station) {
        return;
    }
    EventBits_t events = xEventGroupGetBits(network);
    if (events & WIFI_ONLINE) {
        offline_since = 0;
        if ((events & WIFI_SETUP) && esp_wifi_set_mode(WIFI_MODE_STA) == ESP_OK) {
            xEventGroupClearBits(network, WIFI_SETUP);
        }
        return;
    }
    if (!offline_since) {
        offline_since = now;
    }
    if (now < next_attempt) {
        return;
    }
    next_attempt = now + 3000000;
    if (!(events & WIFI_SETUP) && (!has_ssid || now - offline_since >= 35000000)) {
        esp_err_t err = enable_setup();
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "Recovery AP failed: %s", esp_err_to_name(err));
        }
    }
    if (has_ssid && (events & WIFI_RETRY)) {
        xEventGroupClearBits(network, WIFI_RETRY);
        if (esp_wifi_connect() != ESP_OK) {
            xEventGroupSetBits(network, WIFI_RETRY);
        }
    }
}

static bool interface_address(esp_netif_t *interface, EventBits_t state, char address[16])
{
    esp_netif_ip_info_t info;
    if (!network || !interface || !(xEventGroupGetBits(network) & state) ||
        esp_netif_get_ip_info(interface, &info) != ESP_OK || !info.ip.addr) {
        return false;
    }
    snprintf(address, 16, IPSTR, IP2STR(&info.ip));
    return true;
}

bool transport_wifi_address(char address[16])
{
    return interface_address(station, WIFI_ONLINE, address);
}

bool transport_wifi_setup(char ssid[20], char key[13])
{
    if (!network || !(xEventGroupGetBits(network) & WIFI_SETUP)) {
        return false;
    }
    strcpy(ssid, ap_name);
    strcpy(key, ap_key);
    return true;
}

bool transport_wifi_setup_address(char address[16])
{
    return interface_address(access_point, WIFI_SETUP, address);
}

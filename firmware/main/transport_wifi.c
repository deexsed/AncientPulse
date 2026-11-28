#include <string.h>
#include <stdio.h>

#include "esp_check.h"
#include "esp_event.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/queue.h"
#include "nvs_flash.h"
#include "sdkconfig.h"

#include "transport.h"

enum {
    GSI_PORT = 8080,
    WIFI_ONLINE = BIT0,
    WIFI_RETRY = BIT1,
};

static const char *TAG = "tracker";
static const int64_t RETRY_US = 3000000;
static const int64_t READ_TIMEOUT_US = 2500000;

static EventGroupHandle_t network;
static esp_netif_t *netif;
static int64_t next_attempt;
static char body[GSI_MAX_BODY + 1];  // Only the HTTP server task accesses it.

static esp_err_t reject(httpd_req_t *request, const char *status)
{
    httpd_resp_set_status(request, status);
    httpd_resp_set_hdr(request, "Connection", "close");
    httpd_resp_send(request, NULL, 0);
    return ESP_FAIL;  // Close without draining an oversized or incomplete request.
}

static esp_err_t receive_gsi(httpd_req_t *request)
{
    size_t length = request->content_len;
    if (length == 0) {
        return reject(request, "400 Bad Request");
    }
    if (length > GSI_MAX_BODY) {
        return reject(request, "413 Content Too Large");
    }
    int64_t deadline = esp_timer_get_time() + READ_TIMEOUT_US;
    size_t used = 0;
    while (used < length) {
        int read = httpd_req_recv(request, body + used, length - used);
        if (read <= 0 || esp_timer_get_time() > deadline) {
            return reject(request, "408 Request Timeout");
        }
        used += (size_t)read;
    }
    switch (transport_publish(body, length)) {
    case GSI_BAD_JSON:
        return reject(request, "400 Bad Request");
    case GSI_FORBIDDEN:
        return reject(request, "403 Forbidden");
    case GSI_OK:
        return httpd_resp_send(request, NULL, 0);
    }
    return ESP_FAIL;
}

static esp_err_t start_http(void)
{
    httpd_handle_t server;
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.server_port = GSI_PORT;
    config.stack_size = 6144;
    config.max_open_sockets = 3;
    config.recv_wait_timeout = 1;
    config.send_wait_timeout = 1;
    config.lru_purge_enable = true;
    ESP_RETURN_ON_ERROR(httpd_start(&server, &config), TAG, "HTTP server");
    const httpd_uri_t uri = {
        .uri = "/gsi",
        .method = HTTP_POST,
        .handler = receive_gsi,
    };
    esp_err_t error = httpd_register_uri_handler(server, &uri);
    if (error != ESP_OK) {
        httpd_stop(server);
    }
    return error;
}

static void network_event(void *ctx, esp_event_base_t base, int32_t id, void *data)
{
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        xEventGroupClearBits(network, WIFI_ONLINE);
        xEventGroupSetBits(network, WIFI_RETRY);
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        xEventGroupSetBits(network, WIFI_RETRY);
    } else if (base == IP_EVENT && id == IP_EVENT_STA_LOST_IP) {
        xEventGroupClearBits(network, WIFI_ONLINE);
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        const ip_event_got_ip_t *event = data;
        ESP_LOGI(TAG, "GSI endpoint http://" IPSTR ":%d/gsi", IP2STR(&event->ip_info.ip), GSI_PORT);
        xEventGroupClearBits(network, WIFI_RETRY);
        xEventGroupSetBits(network, WIFI_ONLINE);
    }
}

static esp_netif_t *start_network(wifi_config_t *wifi)
{
    ESP_ERROR_CHECK(nvs_flash_init());
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_t *netif = esp_netif_create_default_wifi_sta();
    ESP_ERROR_CHECK(netif ? ESP_OK : ESP_ERR_NO_MEM);
    wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&init));
    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, network_event, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, ESP_EVENT_ANY_ID, network_event, NULL));
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, wifi));
    ESP_ERROR_CHECK(esp_wifi_start());
    return netif;
}


bool transport_wifi_configured(void)
{
    size_t ssid_length = strlen(CONFIG_TRACKER_WIFI_SSID);
    size_t password_length = strlen(CONFIG_TRACKER_WIFI_PASSWORD);
    return ssid_length > 0 && ssid_length <= sizeof(((wifi_sta_config_t *)0)->ssid) &&
        password_length >= 8 && password_length < sizeof(((wifi_sta_config_t *)0)->password);
}

esp_err_t transport_wifi_start(void)
{
    wifi_config_t wifi = {.sta = {
        .threshold.authmode = WIFI_AUTH_WPA2_PSK,
        .pmf_cfg.capable = true,
    }};
    memcpy(wifi.sta.ssid, CONFIG_TRACKER_WIFI_SSID, strlen(CONFIG_TRACKER_WIFI_SSID));
    memcpy(wifi.sta.password, CONFIG_TRACKER_WIFI_PASSWORD, strlen(CONFIG_TRACKER_WIFI_PASSWORD));
    network = xEventGroupCreate();
    ESP_RETURN_ON_FALSE(network, ESP_ERR_NO_MEM, TAG, "event group");
    netif = start_network(&wifi);
    return start_http();
}

void transport_wifi_poll(int64_t now)
{
    if (!network) {
        return;
    }
    EventBits_t events = xEventGroupGetBits(network);
    if ((events & WIFI_RETRY) && now >= next_attempt) {
        xEventGroupClearBits(network, WIFI_RETRY);
        next_attempt = now + RETRY_US;
        if (esp_wifi_connect() != ESP_OK) {
            xEventGroupSetBits(network, WIFI_RETRY);
        }
    }
}

bool transport_wifi_address(char address[16])
{
    if (!network || !(xEventGroupGetBits(network) & WIFI_ONLINE)) {
        return false;
    }
    esp_netif_ip_info_t info;
    if (esp_netif_get_ip_info(netif, &info) != ESP_OK || !info.ip.addr) {
        return false;
    }
    snprintf(address, 16, IPSTR, IP2STR(&info.ip));
    return true;
}

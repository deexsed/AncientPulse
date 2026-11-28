#include "device_http.h"

#include <stdio.h>
#include <string.h>
#include "esp_timer.h"
#include "lwip/sockets.h"
#include "transport.h"

static char body[GSI_MAX_BODY + 1];

static esp_err_t respond(httpd_req_t *request, const char *status, const char *data)
{
    httpd_resp_set_status(request, status);
    return httpd_resp_sendstr(request, data);
}

static bool read_body(httpd_req_t *request, size_t capacity)
{
    size_t length = request->content_len;
    if (!length || length >= capacity) {
        return false;
    }
    size_t used = 0;
    int64_t deadline = esp_timer_get_time() + 2500000;
    while (used < length) {
        int got = httpd_req_recv(request, body + used, length - used);
        if (got <= 0 || esp_timer_get_time() > deadline) {
            return false;
        }
        used += (size_t)got;
    }
    body[length] = 0;
    return true;
}

static esp_err_t receive_gsi(httpd_req_t *request)
{
    if (request->content_len >= sizeof(body)) {
        respond(request, "413 Content Too Large", "");
        return ESP_FAIL;
    }
    if (!read_body(request, sizeof(body))) {
        respond(request, "400 Bad Request", "");
        return ESP_FAIL;
    }
    switch (transport_publish(body, request->content_len, GSI_SOURCE_WIFI)) {
    case GSI_OK: return httpd_resp_send(request, NULL, 0);
    case GSI_FORBIDDEN: return respond(request, "403 Forbidden", "");
    case GSI_BAD_JSON: return respond(request, "400 Bad Request", "");
    }
    return ESP_FAIL;
}

bool device_http_authorized(httpd_req_t *request, bool allow_recovery)
{
    char header[73];
    if (httpd_req_get_hdr_value_str(request, "Authorization", header, sizeof(header)) != ESP_OK ||
        strncmp(header, "Bearer ", 7) != 0) {
        return false;
    }
    if (device_settings_authorized(header + 7)) {
        return true;
    }
    char ssid[20], key[13];
    struct sockaddr_in local = {0};
    socklen_t size = sizeof(local);
    return allow_recovery && transport_wifi_setup(ssid, key) && strcmp(header + 7, key) == 0 &&
        getsockname(httpd_req_to_sockfd(request), (struct sockaddr *)&local, &size) == 0 &&
        local.sin_family == AF_INET && local.sin_addr.s_addr == inet_addr("192.168.4.1");
}

static esp_err_t settings_get(httpd_req_t *request)
{
    if (!device_http_authorized(request, true)) {
        return respond(request, "403 Forbidden", "");
    }
    char json[360];
    if (device_settings_json(json, sizeof(json)) < 0) {
        return respond(request, "500 Internal Server Error", "");
    }
    httpd_resp_set_type(request, "application/json");
    return httpd_resp_sendstr(request, json);
}

static esp_err_t settings_post(httpd_req_t *request)
{
    if (!device_http_authorized(request, true)) {
        respond(request, "403 Forbidden", "");
        return ESP_FAIL;
    }
    if (!read_body(request, 769)) {
        respond(request, "400 Bad Request", "");
        return ESP_FAIL;
    }
    bool restart = false;
    esp_err_t err = device_settings_apply(body, request->content_len, &restart);
    if (err == ESP_ERR_INVALID_ARG) {
        return respond(request, "400 Bad Request", "");
    }
    if (err != ESP_OK) {
        return respond(request, "500 Internal Server Error", "");
    }
    err = httpd_resp_sendstr(request, restart ? "restarting" : "saved");
    if (restart) {
        device_restart_soon();
    }
    return err;
}

static esp_err_t status_get(httpd_req_t *request)
{
    if (!device_http_authorized(request, false)) {
        return respond(request, "403 Forbidden", "");
    }
    device_activity_t activity = device_activity_get();
    char ip[16] = "";
    transport_wifi_address(ip);
    char json[140];
    int age = activity.last_packet_us ? (int)((esp_timer_get_time() - activity.last_packet_us) / 1000000) : -1;
    snprintf(json, sizeof(json), "{\"ip\":\"%s\",\"source\":%u,\"age\":%d}", ip, (unsigned)activity.source, age);
    httpd_resp_set_type(request, "application/json");
    return httpd_resp_sendstr(request, json);
}

esp_err_t device_http_start(void)
{
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.server_port = 8080;
    config.stack_size = 7168;
    config.max_open_sockets = 4;
    config.recv_wait_timeout = 2;
    config.send_wait_timeout = 2;
    config.lru_purge_enable = true;
    httpd_handle_t server;
    esp_err_t err = httpd_start(&server, &config);
    if (err != ESP_OK) {
        return err;
    }
    const httpd_uri_t routes[] = {
        {.uri = "/gsi", .method = HTTP_POST, .handler = receive_gsi},
        {.uri = "/api/settings", .method = HTTP_GET, .handler = settings_get},
        {.uri = "/api/settings", .method = HTTP_POST, .handler = settings_post},
        {.uri = "/api/status", .method = HTTP_GET, .handler = status_get},
        {.uri = "/api/update", .method = HTTP_POST, .handler = device_update_upload},
    };
    for (size_t i = 0; i < sizeof(routes) / sizeof(*routes); ++i) {
        err = httpd_register_uri_handler(server, &routes[i]);
        if (err != ESP_OK) {
            httpd_stop(server);
            return err;
        }
    }
    return ESP_OK;
}

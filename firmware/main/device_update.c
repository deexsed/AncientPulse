#include "device_http.h"

#include <stdio.h>
#include <string.h>
#include "device_settings.h"
#include "esp_app_desc.h"
#include "esp_ota_ops.h"
#include "esp_timer.h"
#include "psa/crypto.h"

static esp_err_t refuse(httpd_req_t *request, const char *status)
{
    httpd_resp_set_status(request, status);
    httpd_resp_sendstr(request, "");
    return ESP_FAIL;
}

esp_err_t device_update_upload(httpd_req_t *request)
{
    if (!device_http_authorized(request, false)) {
        return refuse(request, "403 Forbidden");
    }
    const esp_partition_t *target = esp_ota_get_next_update_partition(NULL);
    if (!target || request->content_len < 256 || request->content_len > target->size) {
        return refuse(request, "413 Content Too Large");
    }
    char expected[65];
    if (httpd_req_get_hdr_value_str(request, "X-Image-SHA256", expected, sizeof(expected)) != ESP_OK ||
        strspn(expected, "0123456789abcdef") != 64) {
        return refuse(request, "400 Bad Request");
    }

    esp_ota_handle_t handle;
    if (esp_ota_begin(target, request->content_len, &handle) != ESP_OK) {
        return refuse(request, "503 Service Unavailable");
    }
    const int64_t deadline = esp_timer_get_time() + INT64_C(60000000);
    size_t left = request->content_len;
    bool valid = true;
    uint8_t buffer[1024];
    psa_hash_operation_t hash = PSA_HASH_OPERATION_INIT;
    if (psa_hash_setup(&hash, PSA_ALG_SHA_256) != PSA_SUCCESS) {
        esp_ota_abort(handle);
        return refuse(request, "500 Internal Server Error");
    }
    while (left) {
        size_t limit = left < sizeof(buffer) ? left : sizeof(buffer);
        int received = httpd_req_recv(request, (char *)buffer, limit);
        if (received <= 0 || esp_timer_get_time() > deadline ||
            psa_hash_update(&hash, buffer, received) != PSA_SUCCESS ||
            esp_ota_write(handle, buffer, received) != ESP_OK) {
            valid = false;
            break;
        }
        left -= received;
    }
    uint8_t digest[32];
    size_t size = 0;
    valid = valid && psa_hash_finish(&hash, digest, sizeof(digest), &size) == PSA_SUCCESS &&
        size == sizeof(digest);
    psa_hash_abort(&hash);
    if (valid) {
        for (size_t i = 0; i < size; ++i) {
            char byte[3];
            snprintf(byte, sizeof(byte), "%02x", digest[i]);
            valid = valid && expected[i * 2] == byte[0] && expected[i * 2 + 1] == byte[1];
        }
    }
    if (!valid) {
        esp_ota_abort(handle);
        return refuse(request, "422 Unprocessable Content");
    }
    esp_app_desc_t description;
    if (esp_ota_end(handle) != ESP_OK ||
        esp_ota_get_partition_description(target, &description) != ESP_OK ||
        strncmp(description.project_name, esp_app_get_description()->project_name,
            sizeof(description.project_name)) != 0 ||
        esp_ota_set_boot_partition(target) != ESP_OK) {
        return refuse(request, "422 Unprocessable Content");
    }
    esp_err_t response = httpd_resp_sendstr(request, "accepted");
    device_restart_soon();
    return response;
}

#pragma once

#include "esp_http_server.h"

esp_err_t device_http_start(void);
esp_err_t device_discovery_start(void);
bool device_http_authorized(httpd_req_t *request, bool allow_recovery);
esp_err_t device_update_upload(httpd_req_t *request);

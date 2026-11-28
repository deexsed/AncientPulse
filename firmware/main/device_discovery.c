#include "device_http.h"

#include <string.h>
#include "device_settings.h"
#include "freertos/task.h"
#include "lwip/sockets.h"
#include "psa/crypto.h"

static void discovery_task(void *arg)
{
    int fd = (int)(intptr_t)arg;
    while (true) {
        uint8_t challenge[20];
        struct sockaddr_in peer;
        socklen_t peer_size = sizeof(peer);
        int received = recvfrom(fd, challenge, sizeof(challenge), 0, (struct sockaddr *)&peer, &peer_size);
        if (received != sizeof(challenge) || memcmp(challenge, "GSI?", 4) != 0) {
            if (received < 0) {
                vTaskDelay(pdMS_TO_TICKS(100));
            }
            continue;
        }
        const device_settings_t settings = device_settings_get();
        psa_key_attributes_t attributes = PSA_KEY_ATTRIBUTES_INIT;
        psa_set_key_type(&attributes, PSA_KEY_TYPE_HMAC);
        psa_set_key_usage_flags(&attributes, PSA_KEY_USAGE_SIGN_MESSAGE);
        psa_set_key_algorithm(&attributes, PSA_ALG_HMAC(PSA_ALG_SHA_256));
        mbedtls_svc_key_id_t key;
        if (psa_import_key(&attributes, (const uint8_t *)settings.token,
            strlen(settings.token), &key) != PSA_SUCCESS) {
            continue;
        }
        uint8_t reply[52] = "GSI!";
        memcpy(reply + 4, challenge + 4, 16);
        size_t mac_length = 0;
        psa_status_t status = psa_mac_compute(key, PSA_ALG_HMAC(PSA_ALG_SHA_256),
            challenge, sizeof(challenge), reply + 20, 32, &mac_length);
        psa_destroy_key(key);
        if (status == PSA_SUCCESS && mac_length == 32) {
            sendto(fd, reply, sizeof(reply), 0, (const struct sockaddr *)&peer, peer_size);
        }
    }
}

esp_err_t device_discovery_start(void)
{
    if (psa_crypto_init() != PSA_SUCCESS) {
        return ESP_FAIL;
    }
    const struct sockaddr_in address = {.sin_family = AF_INET, .sin_port = htons(8081)};
    int fd = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (fd < 0) {
        return ESP_FAIL;
    }
    if (bind(fd, (const struct sockaddr *)&address, sizeof(address)) != 0 ||
        xTaskCreate(discovery_task, "device_discovery", 4096, (void *)(intptr_t)fd, 3, NULL) != pdPASS) {
        close(fd);
        return ESP_FAIL;
    }
    return ESP_OK;
}

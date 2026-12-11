#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "nvs.h"
#include "nvs_manager.h"
#include "wifi_manager.h"
#include "portal_manager.h"

static const char *TAG = "main";

void app_main(void)
{
    ESP_LOGI(TAG, "Voltnite MT1 starting");

    ESP_ERROR_CHECK(nvs_init());
    portal_init();
    wifi_init();

    device_config_t cfg = {0};
    esp_err_t err = config_load(&cfg);
    bool configured = err == ESP_OK;

    if (!configured && err != ESP_ERR_NVS_NOT_FOUND &&
        err != ESP_ERR_NVS_INVALID_LENGTH && err != ESP_ERR_INVALID_STATE) {
        ESP_ERROR_CHECK(err);
    }

    while (true) {
        if (!configured) {
            ESP_LOGI(TAG, "Setup required");
            err = portal_run();
            if (err != ESP_OK) {
                ESP_LOGE(TAG, "Portal error: %s", esp_err_to_name(err));
                vTaskDelay(pdMS_TO_TICKS(2000));
                continue;
            }

            ESP_ERROR_CHECK(config_load(&cfg));
            configured = true;
            ESP_LOGI(TAG, "Configuration saved; setup hotspot closed");
        }

        ESP_LOGI(TAG, "Connecting to saved Wi-Fi");
        if (wifi_connect(&cfg) != ESP_OK) {
            ESP_LOGW(TAG, "Wi-Fi unavailable; reopening setup hotspot");
            configured = false;
            continue;
        }

        ESP_LOGI(TAG, "DEVICE READY");
        wifi_wait_disconnect();

        ESP_LOGW(TAG, "DEVICE NOT READY; reconnecting");
        wifi_stop();
    }
}

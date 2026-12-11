#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/event_groups.h"
#include "esp_wifi.h"
#include "esp_netif.h"
#include "esp_event.h"
#include "esp_log.h"
#include "wifi_manager.h"

#define WIFI_CONNECTED_BIT BIT0
#define WIFI_DISCONNECTED_BIT BIT1
#define WIFI_STARTED_BIT BIT2
#define WIFI_STOPPED_BIT BIT3
#define MAXIMUM_RETRY_COUNT 5
#define CONNECT_TIMEOUT_MS 15000

static const char *TAG = "wifi_manager";
static EventGroupHandle_t s_wifi_event_group;
static esp_netif_t *s_sta;

static void event_handler(void *arg, esp_event_base_t event_base,
                          int32_t event_id, void *event_data)
{
    if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_START) {
        xEventGroupSetBits(s_wifi_event_group, WIFI_STARTED_BIT);
    } else if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_STOP) {
        xEventGroupSetBits(s_wifi_event_group, WIFI_STOPPED_BIT);
    } else if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_AP_STOP) {
        xEventGroupSetBits(s_wifi_event_group, WIFI_STOPPED_BIT);
    } else if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_DISCONNECTED) {
        wifi_event_sta_disconnected_t *event = event_data;
        ESP_LOGW(TAG, "Wi-Fi disconnected, reason=%u", (unsigned)event->reason);
        xEventGroupClearBits(s_wifi_event_group, WIFI_CONNECTED_BIT);
        xEventGroupSetBits(s_wifi_event_group, WIFI_DISCONNECTED_BIT);
    } else if (event_base == IP_EVENT && event_id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *event = event_data;
        if (event->esp_netif == s_sta) {
            ESP_LOGI(TAG, "Got IP: " IPSTR, IP2STR(&event->ip_info.ip));
            xEventGroupClearBits(s_wifi_event_group, WIFI_DISCONNECTED_BIT);
            xEventGroupSetBits(s_wifi_event_group, WIFI_CONNECTED_BIT);
        }
    } else if (event_base == IP_EVENT && event_id == IP_EVENT_STA_LOST_IP) {
        xEventGroupClearBits(s_wifi_event_group, WIFI_CONNECTED_BIT);
        xEventGroupSetBits(s_wifi_event_group, WIFI_DISCONNECTED_BIT);
    }
}

void wifi_init(void)
{
    s_wifi_event_group = xEventGroupCreate();
    ESP_ERROR_CHECK(s_wifi_event_group ? ESP_OK : ESP_ERR_NO_MEM);

    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    s_sta = esp_netif_create_default_wifi_sta();
    esp_netif_t *ap = esp_netif_create_default_wifi_ap();
    ESP_ERROR_CHECK(s_sta && ap ? ESP_OK : ESP_ERR_NO_MEM);

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));
    // Application NVS is the only source of saved credentials.
    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID,
                                              event_handler, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP,
                                              event_handler, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_LOST_IP,
                                              event_handler, NULL));
}

void wifi_stop(void)
{
    xEventGroupClearBits(s_wifi_event_group, WIFI_STOPPED_BIT);
    ESP_ERROR_CHECK(esp_wifi_stop());
    EventBits_t bits = xEventGroupWaitBits(s_wifi_event_group, WIFI_STOPPED_BIT,
                                         pdTRUE, pdFALSE, pdMS_TO_TICKS(5000));
    ESP_ERROR_CHECK((bits & WIFI_STOPPED_BIT) ? ESP_OK : ESP_ERR_TIMEOUT);
    xEventGroupClearBits(s_wifi_event_group, WIFI_CONNECTED_BIT |
                        WIFI_DISCONNECTED_BIT | WIFI_STARTED_BIT);
}

esp_err_t wifi_connect(const device_config_t *cfg)
{
    wifi_config_t wifi_cfg = {0};
    memcpy(wifi_cfg.sta.ssid, cfg->ssid, strlen(cfg->ssid));
    memcpy(wifi_cfg.sta.password, cfg->password, strlen(cfg->password));
    wifi_cfg.sta.threshold.authmode = cfg->password[0] ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN;
    wifi_cfg.sta.pmf_cfg.capable = true;

    for (int retry = 0; retry < MAXIMUM_RETRY_COUNT; retry++) {
        xEventGroupClearBits(s_wifi_event_group, WIFI_STARTED_BIT |
                             WIFI_CONNECTED_BIT | WIFI_DISCONNECTED_BIT);
        ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
        ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wifi_cfg));
        ESP_ERROR_CHECK(esp_wifi_start());

        EventBits_t bits = xEventGroupWaitBits(s_wifi_event_group, WIFI_STARTED_BIT,
                                             pdTRUE, pdFALSE, pdMS_TO_TICKS(5000));
        if ((bits & WIFI_STARTED_BIT) && esp_wifi_connect() == ESP_OK) {
            bits = xEventGroupWaitBits(s_wifi_event_group,
                                       WIFI_CONNECTED_BIT | WIFI_DISCONNECTED_BIT,
                                       pdFALSE, pdFALSE, pdMS_TO_TICKS(CONNECT_TIMEOUT_MS));
            if ((bits & WIFI_CONNECTED_BIT) && !(bits & WIFI_DISCONNECTED_BIT)) {
                return ESP_OK;
            }
        }

        ESP_LOGW(TAG, "Connection attempt %d/%d failed", retry + 1, MAXIMUM_RETRY_COUNT);
        wifi_stop();
        if (retry + 1 < MAXIMUM_RETRY_COUNT) {
            vTaskDelay(pdMS_TO_TICKS(1000U << retry));
        }
    }
    return ESP_ERR_TIMEOUT;
}

void wifi_wait_disconnect(void)
{
    xEventGroupWaitBits(s_wifi_event_group, WIFI_DISCONNECTED_BIT,
                        pdFALSE, pdFALSE, portMAX_DELAY);
}

void wifi_start_ap(const char *ssid, const char *password)
{
    wifi_config_t cfg = {0};
    memcpy(cfg.ap.ssid, ssid, strlen(ssid));
    cfg.ap.ssid_len = strlen(ssid);
    memcpy(cfg.ap.password, password, strlen(password));
    cfg.ap.channel = 1;
    cfg.ap.max_connection = 1;
    cfg.ap.authmode = WIFI_AUTH_WPA2_PSK;
    cfg.ap.pmf_cfg.capable = true;

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_AP));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &cfg));
    ESP_ERROR_CHECK(esp_wifi_start());
}

#include <string.h>
#include "nvs.h"
#include "nvs_flash.h"
#include "nvs_manager.h"

#define CONFIG_VERSION 1
#define CONFIG_NAMESPACE "mt1"
#define CONFIG_KEY "device_cfg"

esp_err_t nvs_init(void)
{
    // Do not silently erase credentials or other persistent data.
    return nvs_flash_init();
}

bool config_valid(const device_config_t *cfg)
{
    size_t ssid_len = strnlen(cfg->ssid, sizeof(cfg->ssid));
    size_t pass_len = strnlen(cfg->password, sizeof(cfg->password));
    size_t token_len = strnlen(cfg->token, sizeof(cfg->token));

    return ssid_len > 0 && ssid_len <= WIFI_SSID_MAX &&
           (pass_len == 0 || (pass_len >= 8 && pass_len <= WIFI_PASS_MAX)) &&
           token_len > 0 && token_len <= MACHINE_TOKEN_MAX;
}

esp_err_t config_load(device_config_t *cfg)
{
    nvs_handle_t handle;
    memset(cfg, 0, sizeof(*cfg));
    esp_err_t err = nvs_open(CONFIG_NAMESPACE, NVS_READONLY, &handle);
    if (err != ESP_OK) {
        return err;
    }

    size_t len = sizeof(*cfg);
    err = nvs_get_blob(handle, CONFIG_KEY, cfg, &len);
    nvs_close(handle);
    if (err == ESP_OK && (len != sizeof(*cfg) ||
                         cfg->version != CONFIG_VERSION || !config_valid(cfg))) {
        err = ESP_ERR_INVALID_STATE;
    }
    if (err != ESP_OK) {
        memset(cfg, 0, sizeof(*cfg));
    }
    return err;
}

esp_err_t config_save(device_config_t *cfg)
{
    if (!config_valid(cfg)) {
        return ESP_ERR_INVALID_ARG;
    }

    cfg->version = CONFIG_VERSION;
    nvs_handle_t handle;
    esp_err_t err = nvs_open(CONFIG_NAMESPACE, NVS_READWRITE, &handle);
    if (err != ESP_OK) {
        return err;
    }

    // One versioned record keeps all provisioning fields together.
    err = nvs_set_blob(handle, CONFIG_KEY, cfg, sizeof(*cfg));
    if (err == ESP_OK) {
        err = nvs_commit(handle);
    }
    nvs_close(handle);
    return err;
}

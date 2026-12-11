#pragma once

#include "esp_err.h"
#include "app_types.h"

esp_err_t nvs_init(void);
bool config_valid(const device_config_t *cfg);
esp_err_t config_load(device_config_t *cfg);
esp_err_t config_save(device_config_t *cfg);

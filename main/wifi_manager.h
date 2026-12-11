#pragma once

#include "esp_err.h"
#include "app_types.h"

void wifi_init(void);
esp_err_t wifi_connect(const device_config_t *cfg);
void wifi_wait_disconnect(void);
void wifi_stop(void);
void wifi_start_ap(const char *ssid, const char *password);

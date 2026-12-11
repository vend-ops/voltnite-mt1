#pragma once

#include <stdbool.h>
#include <stdint.h>

#define WIFI_SSID_MAX 32
#define WIFI_PASS_MAX 63
#define MACHINE_TOKEN_MAX 1024

typedef struct {
    uint32_t version;
    char ssid[WIFI_SSID_MAX + 1];
    char password[WIFI_PASS_MAX + 1];
    char token[MACHINE_TOKEN_MAX + 1];
} device_config_t;

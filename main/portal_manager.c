#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/task.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_random.h"
#include "bootloader_random.h"
#include "nvs_manager.h"
#include "wifi_manager.h"
#include "portal_manager.h"

#define PORTAL_SAVED_BIT BIT0
#define FORM_MAX 4096

static const char *TAG = "portal_manager";
static EventGroupHandle_t s_portal_event_group;
static char s_ap_password[25];
static char s_nonce[33];

static const char *s_page =
    "<!doctype html><html lang='en'><head><meta charset='utf-8'>"
    "<meta name='viewport' content='width=device-width,initial-scale=1'>"
    "<title>Voltnite MT1 Setup</title><style>"
    "body{font:16px system-ui;background:#101820;color:#f3f6fa;margin:0;padding:24px}"
    "main{max-width:420px;margin:30px auto}label{display:block;margin:16px 0 6px}"
    "input,button{box-sizing:border-box;width:100%;padding:12px;border-radius:8px;"
    "font:inherit;border:1px solid #667380}button{margin-top:24px;background:#a7e8d1;"
    "color:#101820;font-weight:bold;cursor:pointer}small{color:#b7c4d0}</style></head>"
    "<body><main><h1>Voltnite MT1</h1><p>Device configuration</p>"
    "<form method='post' action='/save' autocomplete='off'>"
    "<input type='hidden' name='nonce' value='%s'>"
    "<label for='ssid'>Wi-Fi SSID</label><input id='ssid' name='ssid' maxlength='32' required>"
    "<label for='password'>Wi-Fi password</label>"
    "<input id='password' name='password' type='password' maxlength='63'>"
    "<small>8–63 bytes, or leave empty for an open network.</small>"
    "<label for='token'>Machine token</label>"
    "<input id='token' name='token' type='password' maxlength='1024' required>"
    "<button type='submit'>Save and connect</button></form></main></body></html>";

static void hex_random(char *out, size_t len)
{
    static const char hex[] = "0123456789abcdef";
    uint8_t bytes[16];
    esp_fill_random(bytes, len / 2);
    for (size_t i = 0; i < len / 2; i++) {
        out[2 * i] = hex[bytes[i] >> 4];
        out[2 * i + 1] = hex[bytes[i] & 15];
    }
    out[len] = '\0';
}

void portal_init(void)
{
    // Enable true entropy before starting Wi-Fi or initializing ADC.
    bootloader_random_enable();
    hex_random(s_ap_password, sizeof(s_ap_password) - 1);
    hex_random(s_nonce, sizeof(s_nonce) - 1);
    bootloader_random_disable();

    s_portal_event_group = xEventGroupCreate();
    ESP_ERROR_CHECK(s_portal_event_group ? ESP_OK : ESP_ERR_NO_MEM);
}

static int hex_value(char c)
{
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'F') {
        return c - 'A' + 10;
    }
    return -1;
}

static bool url_decode(const char *src, char *dst, size_t cap)
{
    size_t len = 0;
    while (*src) {
        unsigned char c = (unsigned char)*src++;
        if (c == '+') {
            c = ' ';
        } else if (c == '%') {
            if (!src[0] || !src[1]) {
                return false;
            }
            int hi = hex_value(src[0]);
            int lo = hex_value(src[1]);
            if (hi < 0 || lo < 0) {
                return false;
            }
            c = (hi << 4) | lo;
            src += 2;
        }
        if (c < 32 || c == 127 || len + 1 >= cap) {
            return false;
        }
        dst[len++] = (char)c;
    }
    dst[len] = '\0';
    return true;
}

static bool parse_form(char *body, device_config_t *cfg)
{
    unsigned seen = 0;
    char nonce[sizeof(s_nonce)] = {0};
    char *next = body;
    while (next) {
        char *field = next;
        next = strchr(field, '&');
        if (next) {
            *next++ = '\0';
        }
        char *value = strchr(field, '=');
        if (!value) {
            return false;
        }
        *value++ = '\0';

        char *dst;
        size_t cap;
        unsigned bit;
        if (strcmp(field, "ssid") == 0) {
            dst = cfg->ssid; cap = sizeof(cfg->ssid); bit = BIT0;
        } else if (strcmp(field, "password") == 0) {
            dst = cfg->password; cap = sizeof(cfg->password); bit = BIT1;
        } else if (strcmp(field, "token") == 0) {
            dst = cfg->token; cap = sizeof(cfg->token); bit = BIT2;
        } else if (strcmp(field, "nonce") == 0) {
            dst = nonce; cap = sizeof(nonce); bit = BIT3;
        } else {
            return false;
        }

        if ((seen & bit) || !url_decode(value, dst, cap)) {
            return false;
        }
        seen |= bit;
    }
    return seen == (BIT0 | BIT1 | BIT2 | BIT3) &&
           strcmp(nonce, s_nonce) == 0 && config_valid(cfg);
}

static esp_err_t page_handler(httpd_req_t *req)
{
    char page[2048];
    int len = snprintf(page, sizeof(page), s_page, s_nonce);
    if (len < 0 || len >= sizeof(page)) {
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Page error");
    }
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    httpd_resp_set_hdr(req, "X-Frame-Options", "DENY");
    return httpd_resp_send(req, page, len);
}

static esp_err_t save_handler(httpd_req_t *req)
{
    if (xEventGroupGetBits(s_portal_event_group) & PORTAL_SAVED_BIT) {
        return httpd_resp_sendstr(req, "Configuration already saved.");
    }
    char type[64];
    if (httpd_req_get_hdr_value_str(req, "Content-Type", type, sizeof(type)) != ESP_OK ||
        strcmp(type, "application/x-www-form-urlencoded") != 0 ||
        req->content_len == 0 || req->content_len > FORM_MAX) {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid form");
    }

    char *body = calloc(req->content_len + 1, 1);
    if (!body) {
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Out of memory");
    }
    size_t received = 0;
    while (received < req->content_len) {
        int len = httpd_req_recv(req, body + received, req->content_len - received);
        if (len <= 0) {
            free(body);
            return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Incomplete form");
        }
        received += len;
    }

    device_config_t cfg = {0};
    bool valid = memchr(body, '\0', received) == NULL && parse_form(body, &cfg);
    free(body);
    if (!valid) {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid credentials or setup session");
    }

    esp_err_t err = config_save(&cfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "NVS save failed: %s", esp_err_to_name(err));
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Save failed; please retry");
    }

    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    esp_err_t response = httpd_resp_sendstr(req,
        "Configuration saved. The hotspot will close and MT1 will connect to Wi-Fi.");
    xEventGroupSetBits(s_portal_event_group, PORTAL_SAVED_BIT);
    return response;
}

esp_err_t portal_run(void)
{
    uint8_t mac[6];
    ESP_ERROR_CHECK(esp_read_mac(mac, ESP_MAC_WIFI_SOFTAP));
    char ssid[32];
    snprintf(ssid, sizeof(ssid), "Voltnite-MT1-%02X%02X%02X", mac[3], mac[4], mac[5]);

    xEventGroupClearBits(s_portal_event_group, PORTAL_SAVED_BIT);
    wifi_start_ap(ssid, s_ap_password);

    httpd_handle_t server = NULL;
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.stack_size = 8192;
    config.recv_wait_timeout = 5;
    esp_err_t err = httpd_start(&server, &config);
    if (err != ESP_OK) {
        wifi_stop();
        return err;
    }

    const httpd_uri_t page = {.uri = "/", .method = HTTP_GET, .handler = page_handler};
    const httpd_uri_t save = {.uri = "/save", .method = HTTP_POST, .handler = save_handler};
    err = httpd_register_uri_handler(server, &page);
    if (err == ESP_OK) {
        err = httpd_register_uri_handler(server, &save);
    }
    if (err == ESP_OK) {
        ESP_LOGI(TAG, "Setup hotspot: %s", ssid);
        // This is a temporary setup-only key, not the saved router password or token.
        ESP_LOGI(TAG, "Setup password: %s", s_ap_password);
        ESP_LOGI(TAG, "Open http://192.168.4.1/");
        xEventGroupWaitBits(s_portal_event_group, PORTAL_SAVED_BIT,
                            pdFALSE, pdFALSE, portMAX_DELAY);
        vTaskDelay(pdMS_TO_TICKS(500));
    }
    ESP_ERROR_CHECK(httpd_stop(server));
    wifi_stop();
    return err;
}

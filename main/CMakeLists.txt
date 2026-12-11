idf_component_register(SRCS "main.c" "wifi_manager.c" "nvs_manager.c" "portal_manager.c"
                       INCLUDE_DIRS "."
                       REQUIRES esp_wifi esp_event esp_netif nvs_flash esp_http_server esp_hw_support bootloader_support)

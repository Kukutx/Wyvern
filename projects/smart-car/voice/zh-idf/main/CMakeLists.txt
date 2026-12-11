idf_component_register(SRCS "main.c" "car_client.c" "mic.c"
                       INCLUDE_DIRS "."
                       REQUIRES driver esp_wifi esp_netif esp_event esp_http_client nvs_flash)

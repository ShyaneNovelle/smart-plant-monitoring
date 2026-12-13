idf_component_register(
    SRCS "main.c"
    INCLUDE_DIRS "." "../include"
    REQUIRES sensors monitoring notifications esp_wifi esp_event esp_netif esp_timer nvs_flash lwip
)
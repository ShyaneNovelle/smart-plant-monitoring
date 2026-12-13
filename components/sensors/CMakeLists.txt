idf_component_register(
    SRCS "sensors.c"
    INCLUDE_DIRS "."
    REQUIRES driver esp_driver_gpio esp_adc esp_timer esp_rom
)
idf_component_register(SRCS "check.c" INCLUDE_DIRS "."
                       PRIV_REQUIRES esp_driver_spi esp_driver_gpio esp_driver_ledc esp_driver_rmt esp_psram spi_flash esp_timer esp_hw_support)

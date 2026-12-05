idf_component_register(SRCS "main.c" "camera.c"
    INCLUDE_DIRS "."
    PRIV_REQUIRES esp_driver_cam esp_driver_gpio esp_timer esp_psram esp_mm hal soc)

set(embed_files ca.pem)

if(CONFIG_EXAMPLE_EAP_METHOD_TLS)
    list(APPEND embed_files client.crt client.key)
endif()

idf_component_register(
    SRCS "wifi_enterprise_main.c" "netpie.c" "camera.c" "camera_upload.c" "muse_uart_test.c"
    INCLUDE_DIRS "."
    PRIV_REQUIRES esp_wifi wpa_supplicant nvs_flash mqtt
                  mbedtls esp_driver_cam esp_driver_gpio esp_driver_uart esp_timer
                  esp_psram esp_mm hal soc
    EMBED_TXTFILES ${embed_files}
)

set(transport_sources "")
if(CONFIG_TRACKER_HAS_USB)
    list(APPEND transport_sources "transport_usb.c")
endif()
if(CONFIG_TRACKER_HAS_WIFI)
    list(APPEND transport_sources "transport_wifi.c")
endif()

idf_component_register(
    SRCS "app_main.c" "gsi.c" "dashboard.c" "icons.c" "match_view.c" "match_notice.c" "panel.c" ${transport_sources}
    INCLUDE_DIRS "."
    EMBED_FILES "dota_icons.bin"
    PRIV_REQUIRES esp_event esp_netif esp_wifi nvs_flash esp_http_server
                  esp_timer esp_lcd esp_rom esp_driver_spi esp_driver_gpio esp_driver_usb_serial_jtag
)

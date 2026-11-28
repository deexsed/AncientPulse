set(transport_sources "")
if(CONFIG_TRACKER_HAS_USB)
    list(APPEND transport_sources "transport_usb.c")
endif()
if(CONFIG_TRACKER_HAS_WIFI)
    list(APPEND transport_sources "transport_wifi.c" "device_http.c" "device_discovery.c" "device_update.c")
endif()

idf_component_register(
    SRCS "app_main.c" "gsi.c" "dashboard.c" "device_settings.c" "icons.c" "match_view.c" "match_notice.c" "objectives.c" "panel.c"
         "../../protocol/icon_atlas.c" "../../protocol/display_glyphs.c" ${transport_sources}
    INCLUDE_DIRS "." "../../protocol"
    EMBED_FILES "dota_icons.bin"
    PRIV_REQUIRES esp_event esp_netif esp_wifi nvs_flash esp_http_server
                  esp_timer esp_lcd esp_rom esp_driver_spi esp_driver_gpio esp_driver_usb_serial_jtag
                  lwip mbedtls esp_hw_support esp_system app_update esp_app_format
)

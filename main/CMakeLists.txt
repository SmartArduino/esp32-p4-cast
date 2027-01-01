idf_component_register(
    SRCS "main.c" "board.c" "net.c" "sys.c" "settings.c" "stage.c" "ui.c" "font_cn_20.c" "font_cn_28.c"
         "screen.c" "fit.c" "yuv.c"
         "mirror_proto.c" "mirror_server.c" "h264.c" "h264_info.c" "jpeg_info.c" "video.c"
         "dlna_core.c" "dlna_server.c" "player.c" "audio_kind.c" "fetch.c" "photo.c" "cover.c" "art.c"
         "airplay.c" "browser.c" "certificate.c"
    INCLUDE_DIRS "."
    EMBED_TXTFILES "../web/index.html"
    PRIV_REQUIRES esp_board_manager gen_bmgr_codes gc4023 nvs_flash esp_timer esp_hw_support esp_mm bootloader_support
                  esp_driver_ppa esp_driver_jpeg esp_lcd pthread json mbedtls
                  p4_wireless esp_wifi esp_netif esp_event esp_http_client esp_http_server esp_https_server
                  raop openh264 mdns)

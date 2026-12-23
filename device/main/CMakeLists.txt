# Touch this file when adding embed/*.img so IDF re-GLOBs.
# Packed families: gnoll boar wight moth pike crow mire_eel ash_rat
#                   wolf spider ogre brigand wyrm hag
# Gear overlays: wep_stick hatchet spear blade helm_cap coif iron shield_round tower
file(GLOB TAMI_ART_EMBED "${CMAKE_CURRENT_LIST_DIR}/embed/*.img")
file(GLOB M8_ART_EMBED "${CMAKE_CURRENT_LIST_DIR}/embed_m8/*.imgz")

idf_component_register(
    SRCS "main.c" "app_lang.c" "app_audio.c" "highscores.c" "ui.c" "dungeon.c" "dungeon_app.c" "dice_app.c"
         "imu_qmi8658.c" "pmic_axp2101.c" "maze_app.c" "lockpick_app.c" "kaiser_app.c"
         "shufflepuck_app.c" "insult_duel_app.c" "lemmings_app.c" "tilt_pong_app.c"
         "forge_app.c" "alchemy_app.c" "caravan_app.c"
         "tavern_app.c" "archery_app.c" "dodger_app.c"
         "magic8_art.c" "magic8_app.c" "art.c" "persist.c"
    INCLUDE_DIRS "."
    REQUIRES tami_sim nvs_flash spiffs esp_timer esp_lcd driver esp_driver_usb_serial_jtag
             waveshare__esp32_s3_touch_amoled_1_75 espressif__esp_io_expander
             espressif__esp_codec_dev espressif__zlib
    EMBED_FILES ${TAMI_ART_EMBED} ${M8_ART_EMBED}
)

file(GLOB UI_SRCS "src/ui/*.c")

idf_component_register(
    SRCS "main.c" "games.c" "score_storage.c" "celebrate.c" "mcp23s17.c" "legends.c" "ui_mailbox.c" ${UI_SRCS}
    INCLUDE_DIRS "." "src/ui" "src"
    PRIV_REQUIRES lvgl__lvgl driver nvs_flash esp_timer
)
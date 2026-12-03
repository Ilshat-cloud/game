file(GLOB_RECURSE UI_SRCS "mcp23s17.c" "score_storage.c" "celebrate.c" "legends.c" "ui/*.c" "ui/*.cpp")

idf_component_register(
    SRCS "main.c" "games.c" "score_storage.c" "celebrate.c" "mcp23s17.c" "legends.c" ${UI_SRCS}
    INCLUDE_DIRS "." "ui"
    PRIV_REQUIRES lvgl__lvgl
)

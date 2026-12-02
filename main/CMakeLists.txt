file(GLOB_RECURSE UI_SRCS "score_storage.c" "celebrate.c" "ui/*.c" "ui/*.cpp")

idf_component_register(
    SRCS "main.c" "games.c" "score_storage.c" "celebrate.c" ${UI_SRCS}
    INCLUDE_DIRS "." "ui"
    PRIV_REQUIRES lvgl__lvgl
)

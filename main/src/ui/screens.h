#ifndef EEZ_LVGL_UI_SCREENS_H
#define EEZ_LVGL_UI_SCREENS_H

#include <lvgl.h>

#ifdef __cplusplus
extern "C" {
#endif

// Screens

enum ScreensEnum {
    _SCREEN_ID_FIRST = 1,
    SCREEN_ID_MAIN = 1,
    SCREEN_ID_LEVELS = 2,
    SCREEN_ID_GAME = 3,
    SCREEN_ID_RESULT = 4,
    _SCREEN_ID_LAST = 4
};

typedef struct _objects_t {
    lv_obj_t *main;
    lv_obj_t *levels;
    lv_obj_t *game;
    lv_obj_t *result;
    lv_obj_t *obj0;
    lv_obj_t *obj1;
    lv_obj_t *status_word;
    lv_obj_t *obj2;
    lv_obj_t *pts_main;
    lv_obj_t *obj3;
    lv_obj_t *obj4;
    lv_obj_t *obj5;
    lv_obj_t *obj6;
    lv_obj_t *obj7;
    lv_obj_t *obj8;
    lv_obj_t *obj9;
    lv_obj_t *obj10;
    lv_obj_t *obj11;
    lv_obj_t *obj12;
    lv_obj_t *obj13;
    lv_obj_t *obj14;
    lv_obj_t *obj15;
    lv_obj_t *obj16;
    lv_obj_t *obj17;
    lv_obj_t *obj18;
    lv_obj_t *obj19;
    lv_obj_t *pts_levels;
    lv_obj_t *lvl_btn_1;
    lv_obj_t *sl1_0;
    lv_obj_t *sl1_1;
    lv_obj_t *sl1_2;
    lv_obj_t *lvl_btn_2;
    lv_obj_t *llock2;
    lv_obj_t *sl2_0;
    lv_obj_t *sl2_1;
    lv_obj_t *sl2_2;
    lv_obj_t *lvl_btn_3;
    lv_obj_t *llock3;
    lv_obj_t *sl3_0;
    lv_obj_t *sl3_1;
    lv_obj_t *sl3_2;
    lv_obj_t *lvl_btn_4;
    lv_obj_t *llock4;
    lv_obj_t *sl4_0;
    lv_obj_t *sl4_1;
    lv_obj_t *sl4_2;
    lv_obj_t *lvl_btn_5;
    lv_obj_t *llock5;
    lv_obj_t *sl5_0;
    lv_obj_t *sl5_1;
    lv_obj_t *sl5_2;
    lv_obj_t *lvl_btn_6;
    lv_obj_t *llock6;
    lv_obj_t *sl6_0;
    lv_obj_t *sl6_1;
    lv_obj_t *sl6_2;
    lv_obj_t *lvl_btn_7;
    lv_obj_t *llock7;
    lv_obj_t *sl7_0;
    lv_obj_t *sl7_1;
    lv_obj_t *sl7_2;
    lv_obj_t *lvl_btn_8;
    lv_obj_t *llock8;
    lv_obj_t *sl8_0;
    lv_obj_t *sl8_1;
    lv_obj_t *sl8_2;
    lv_obj_t *lvl_btn_9;
    lv_obj_t *llock9;
    lv_obj_t *sl9_0;
    lv_obj_t *sl9_1;
    lv_obj_t *sl9_2;
    lv_obj_t *secret_btn;
    lv_obj_t *sskull;
    lv_obj_t *obj20;
    lv_obj_t *obj21;
    lv_obj_t *obj22;
    lv_obj_t *obj23;
    lv_obj_t *pts_game;
    lv_obj_t *obj24;
    lv_obj_t *legend_label;
    lv_obj_t *obj25;
    lv_obj_t *led_1;
    lv_obj_t *led_2;
    lv_obj_t *led_3;
    lv_obj_t *led_4;
    lv_obj_t *led_5;
    lv_obj_t *led_7;
    lv_obj_t *led_8;
    lv_obj_t *led_9;
    lv_obj_t *led_6;
    lv_obj_t *led_10;
    lv_obj_t *obj26;
    lv_obj_t *start_game_btn;
    lv_obj_t *stop_game_btn;
    lv_obj_t *countdown_image;
    lv_obj_t *obj27;
    lv_obj_t *obj28;
    lv_obj_t *obj29;
    lv_obj_t *obj30;
    lv_obj_t *pts_result;
    lv_obj_t *metrics_ms;
    lv_obj_t *metrics_points;
    lv_obj_t *obj31;
    lv_obj_t *obj32;
    lv_obj_t *repeat_level_btn;
    lv_obj_t *next_round_btn;
    lv_obj_t *result_star_1;
    lv_obj_t *result_star_2;
    lv_obj_t *result_star_3;
} objects_t;

extern objects_t objects;

void create_screen_main();
void tick_screen_main();

void create_screen_levels();
void tick_screen_levels();

void create_screen_game();
void tick_screen_game();

void create_screen_result();
void tick_screen_result();

void tick_screen_by_id(enum ScreensEnum screenId);
void tick_screen(int screen_index);

void create_screens();

#ifdef __cplusplus
}
#endif

#endif /*EEZ_LVGL_UI_SCREENS_H*/
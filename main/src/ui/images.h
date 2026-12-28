#ifndef EEZ_LVGL_UI_IMAGES_H
#define EEZ_LVGL_UI_IMAGES_H

#include <lvgl.h>

#ifdef __cplusplus
extern "C" {
#endif

extern const lv_img_dsc_t img_icon_02;
extern const lv_img_dsc_t img_icon_03;
extern const lv_img_dsc_t img_icon_04;
extern const lv_img_dsc_t img_icon_05;
extern const lv_img_dsc_t img_icon_06;
extern const lv_img_dsc_t img_icon_07;
extern const lv_img_dsc_t img_icon_08;
extern const lv_img_dsc_t img_icon_09;
extern const lv_img_dsc_t img_icon_10;
extern const lv_img_dsc_t img_icon_11;
extern const lv_img_dsc_t img_icon_12;
extern const lv_img_dsc_t img_dot_off;
extern const lv_img_dsc_t img_dot_on;
extern const lv_img_dsc_t img_lock;
extern const lv_img_dsc_t img_star_off;
extern const lv_img_dsc_t img_star_on;
extern const lv_img_dsc_t img_star_on_20;
extern const lv_img_dsc_t img_star_off_20;
extern const lv_img_dsc_t img_star_on_24;
extern const lv_img_dsc_t img_star_on_52;
extern const lv_img_dsc_t img_lock_26;
extern const lv_img_dsc_t img_back_36;
extern const lv_img_dsc_t img_btn_play_36;
extern const lv_img_dsc_t img_btn_stop_36;
extern const lv_img_dsc_t img_btn_retry_36;
extern const lv_img_dsc_t img_btn_next_36;
extern const lv_img_dsc_t img_skull_64;
extern const lv_img_dsc_t img_spark_16;
extern const lv_img_dsc_t img_icon_rhythm;
extern const lv_img_dsc_t img_countdown_1;
extern const lv_img_dsc_t img_countdown_2;
extern const lv_img_dsc_t img_countdown_3;

#ifndef EXT_IMG_DESC_T
#define EXT_IMG_DESC_T
typedef struct _ext_img_desc_t {
    const char *name;
    const lv_img_dsc_t *img_dsc;
} ext_img_desc_t;
#endif

extern const ext_img_desc_t images[32];

#ifdef __cplusplus
}
#endif

#endif /*EEZ_LVGL_UI_IMAGES_H*/
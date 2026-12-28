#include "ui_mailbox.h"
#include "lvgl.h"
#include "screens.h"
#include "images.h"
#include "celebrate.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"

static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static bool s_celebrate_pending;
static uint16_t s_leds;
static uint16_t s_btns;
static uint8_t s_countdown;
static uint8_t s_countdown_applied;
static uint8_t s_last_countdown = 0xFF;
static lv_obj_t *s_last_countdown_img;
static lv_timer_t *s_timer;
static lv_obj_t *s_last_objects[10];
static uint32_t s_last_colors[10];
static bool s_color_valid[10];

static void ui_mb_timer_cb(lv_timer_t *timer);
static void ui_mb_apply_mirror(uint16_t leds, uint16_t btns);
static void ui_mb_apply_countdown(uint8_t value);

void ui_mb_init(void) {
    if (s_timer == NULL) {
        s_timer = lv_timer_create(ui_mb_timer_cb, 50, NULL);
        if (s_timer == NULL) {
            ESP_LOGE("UI_MAILBOX", "Failed to create timer");
        }
    }
}
void ui_mb_celebrate(void) {
    portENTER_CRITICAL(&s_lock);
    s_celebrate_pending = true;
    portEXIT_CRITICAL(&s_lock);
}
void ui_mb_mirror_leds(uint16_t leds) {
    portENTER_CRITICAL(&s_lock);
    s_leds = leds & 0x03FFu;
    portEXIT_CRITICAL(&s_lock);
}
void ui_mb_mirror_btns(uint16_t btns) {
    portENTER_CRITICAL(&s_lock);
    s_btns = btns & 0x03FFu;
    portEXIT_CRITICAL(&s_lock);
}
void ui_mb_set_countdown(uint8_t value) {
    portENTER_CRITICAL(&s_lock);
    s_countdown = (value >= 1 && value <= 3) ? value : 0;
    portEXIT_CRITICAL(&s_lock);
}
bool ui_mb_is_countdown_hidden(void) {
    bool hidden;
    portENTER_CRITICAL(&s_lock);
    hidden = (s_countdown_applied == 0);
    portEXIT_CRITICAL(&s_lock);
    return hidden;
}
// Вызывается только из LVGL при переходе на игровой экран.
void ui_mb_invalidate_mirror(void) {
    for (int i = 0; i < 10; i++) {
        s_color_valid[i] = false;
    }
    s_last_countdown = 0xFF;
}
static void ui_mb_timer_cb(lv_timer_t *timer) {
    (void)timer;
    bool celebrate;
    uint16_t leds, btns;
    uint8_t countdown;
    portENTER_CRITICAL(&s_lock);
    celebrate = s_celebrate_pending;
    s_celebrate_pending = false;
    leds = s_leds;
    btns = s_btns;
    countdown = s_countdown;
    portEXIT_CRITICAL(&s_lock);
    if (celebrate) {
        celebrate_fireworks();
    }
    // Перепроверяем объекты и при отсутствии новых масок: экран мог создаться позже.
    ui_mb_apply_mirror(leds, btns);
    ui_mb_apply_countdown(countdown);
}
static void ui_mb_apply_countdown(uint8_t value) {
    lv_obj_t *img = objects.countdown_image;
    if (img == NULL || !lv_obj_is_valid(img)) {
        s_last_countdown = 0xFF;
        s_last_countdown_img = NULL;
        portENTER_CRITICAL(&s_lock);
        s_countdown_applied = 0;
        portEXIT_CRITICAL(&s_lock);
        return;
    }
    if (s_last_countdown == value && s_last_countdown_img == img) {
        return;
    }
    uint8_t applied = 0;
    if (value == 0 || value > 3) {
        lv_obj_add_flag(img, LV_OBJ_FLAG_HIDDEN);
    } else {
        static const lv_img_dsc_t *const k_imgs[3] = {
            &img_countdown_1,
            &img_countdown_2,
            &img_countdown_3,
        };
        lv_image_set_src(img, k_imgs[value - 1]);
        lv_obj_remove_flag(img, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(img);
        applied = value;
    }
    s_last_countdown = value;
    s_last_countdown_img = img;
    portENTER_CRITICAL(&s_lock);
    s_countdown_applied = applied;
    portEXIT_CRITICAL(&s_lock);
}
static void ui_mb_apply_mirror(uint16_t leds, uint16_t btns) {
    lv_obj_t *circles[10] = {
        objects.led_1, objects.led_2, objects.led_3, objects.led_4, objects.led_5,
        objects.led_6, objects.led_7, objects.led_8, objects.led_9, objects.led_10,
    };
    for (int i = 0; i < 10; i++) {
        lv_obj_t *c = circles[i];
        uint16_t bit = (uint16_t)(1u << i);
        uint32_t col = (btns & bit) ? UI_MB_BTN_ON : ((leds & bit) ? UI_MB_LED_ON : UI_MB_OFF);
        if (c == NULL || !lv_obj_is_valid(c)) {
            s_color_valid[i] = false;
            continue;
        }
        if (s_color_valid[i] && s_last_objects[i] == c && s_last_colors[i] == col) {
            continue;
        }
        lv_obj_set_style_bg_color(c, lv_color_hex(col), LV_PART_MAIN | LV_STATE_DEFAULT);
        lv_obj_set_style_bg_opa(c, LV_OPA_COVER, LV_PART_MAIN | LV_STATE_DEFAULT);
        lv_obj_set_style_bg_grad_color(c, lv_color_hex(col), LV_PART_MAIN | LV_STATE_DEFAULT);
        s_last_objects[i] = c;
        s_last_colors[i] = col;
        s_color_valid[i] = true;
    }
}
void ui_mb_poll(void) {
    if (s_timer == NULL) {
        ui_mb_timer_cb(NULL);
    }
}

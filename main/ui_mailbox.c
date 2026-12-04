#include "ui_mailbox.h"
#include "lvgl.h"
#include "celebrate.h"

// Прототипы локальных функций (реализация ниже)
static void ui_mb_timer_cb(lv_timer_t *t);

// Ящик: одна заявка на салют. Мьютекс не нужен: флаг атомарный,
// повторный вызов во время полёта игнорируется самим celebrate.
static volatile bool s_celebrate_pending = false;

static lv_timer_t *s_mb_timer = NULL;

void ui_mb_init(void) {
    if (s_mb_timer != NULL) {
        return;
    }
    s_mb_timer = lv_timer_create(ui_mb_timer_cb, 50, NULL);
}

void ui_mb_celebrate(void) {
    s_celebrate_pending = true;
}

// Исполняется в контексте LVGL (ядро 0, мьютекс уже взят адаптером).
static void ui_mb_timer_cb(lv_timer_t *t) {
    (void)t;
    if (s_celebrate_pending) {
        s_celebrate_pending = false;
        celebrate_fireworks();
    }
}

void ui_mb_poll(void) {
    // Совместимость: если lv_timer не завёлся, исполняем заявки прямо здесь
    // (вызывать только из LVGL-контекста!).
    if (s_mb_timer == NULL) {
        ui_mb_timer_cb(NULL);
    }
}

#include "ui_mailbox.h"
#include "lvgl.h"
#include "screens.h"
#include "esp_log.h"

static const char *MB_TAG = "UI_MAILBOX"; // led_1..led_10 (Name виджетов из EEZ)
#include "celebrate.h"

// Прототипы локальных функций (реализация ниже)
static void ui_mb_timer_cb(lv_timer_t *t);
static void ui_mb_apply_mirror(uint16_t leds, uint16_t btns);

// Ящик: заявки от игры. Мьютекс не нужен: пишем/читаем атомарно,
// гонка = повтор тика (50 мс), глазом не видно.
static volatile bool s_celebrate_pending = false;
static volatile bool s_mirror_leds_pending = false;
static volatile bool s_mirror_btns_pending = false;
static uint16_t s_mirror_leds = 0;
static uint16_t s_mirror_btns = 0;
// Текущее состояние экрана. Старт с невозможной метки, чтобы первая
// реальная маска гарантированно отрисовалась (без дёрга дальше —
// сверяем маски и не трогаем стиль, если совпали).
static uint16_t s_shown_leds = 0xFFFF;
static uint16_t s_shown_btns = 0xFFFF;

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

void ui_mb_mirror_leds(uint16_t leds) {
    s_mirror_leds = (uint16_t)(leds & 0x03FFu);
    s_mirror_leds_pending = true;
}

void ui_mb_mirror_btns(uint16_t btns) {
    s_mirror_btns = (uint16_t)(btns & 0x03FFu);
    s_mirror_btns_pending = true;
}

// Исполняется в контексте LVGL (ядро 0, мьютекс уже взят адаптером).
static void ui_mb_timer_cb(lv_timer_t *t) {
    static int s_mb_ticks = 0;
    if ((++s_mb_ticks % 20) == 0) {
        ESP_LOGI(MB_TAG, "timer alive, leds=0x%03X btns=0x%03X shown=%03X/%03X",
                 s_mirror_leds, s_mirror_btns, s_shown_leds, s_shown_btns);
    }
    (void)t;
    if (s_celebrate_pending) {
        s_celebrate_pending = false;
        celebrate_fireworks();
    }
    if (s_mirror_leds_pending || s_mirror_btns_pending) {
        if (s_mirror_leds_pending) {
            s_mirror_leds_pending = false;
            s_shown_leds = s_mirror_leds;
        }
        if (s_mirror_btns_pending) {
            s_mirror_btns_pending = false;
            s_shown_btns = s_mirror_btns;
        }
        ui_mb_apply_mirror(s_shown_leds, s_shown_btns);
    }
}

// Круги в порядке твоего списка: led_1..led_5, led_7, led_8, led_9, led_6, led_10.
// Бит (n-1): сначала фиолетовый кнопки, поверх — белый светодиода.
static int s_mb_applied = 0;

static void ui_mb_apply_mirror(uint16_t leds, uint16_t btns) {
    int nulls = 0;
    lv_obj_t *circles[10] = {
        objects.led_1, objects.led_2, objects.led_3, objects.led_4, objects.led_5,
        objects.led_7, objects.led_8, objects.led_9, objects.led_6, objects.led_10,
    };
    for (int i = 0; i < 10; i++) {
        lv_obj_t *c = circles[i];
        if (c == NULL) {
            nulls++;
            continue;
        }
        bool b = (btns & (uint16_t)(1u << i)) != 0;
        bool l = (leds & (uint16_t)(1u << i)) != 0;
        uint32_t col = UI_MB_OFF;
        if (b) {
            col = UI_MB_BTN_ON;
        }
        if (l) {
            col = UI_MB_LED_ON;
        }
        lv_obj_set_style_bg_color(c, lv_color_hex(col), LV_PART_MAIN | LV_STATE_DEFAULT);
        lv_obj_set_style_bg_opa(c, LV_OPA_COVER, LV_PART_MAIN | LV_STATE_DEFAULT);
        lv_obj_set_style_bg_grad_color(c, lv_color_hex(col), LV_PART_MAIN | LV_STATE_DEFAULT);
    }
    if (((++s_mb_applied % 10) == 1) || (nulls > 0)) {
        ESP_LOGI(MB_TAG, "applied leds=0x%03X btns=0x%03X nulls=%d", leds, btns, nulls);
    }
}

void ui_mb_poll(void) {
    // Совместимость: если lv_timer не завёлся, исполняем заявки прямо здесь
    // (вызывать только из LVGL-контекста!).
    if (s_mb_timer == NULL) {
        ui_mb_timer_cb(NULL);
    }
}

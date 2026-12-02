#include "celebrate.h"
#include "lvgl.h"
#include "games.h"    // write_arcade_leds
#include "score_storage.h"
#include "esp_log.h"
#include <stdlib.h>

static const char *TAG = "celebrate";

#define FW_MAX 42

typedef struct {
    lv_obj_t *led;
    float x, y, vx, vy;
    int life, maxlife;
} fw_part_t;

static fw_part_t parts[FW_MAX];
static int n_parts = 0;
static lv_timer_t *fw_timer = NULL;
static int fw_frame = 0;
static int fw_bursts = 0;
static uint8_t fw_color = 0;

// Прототипы локальных функций (реализация ниже)
static void fw_spawn_burst(lv_obj_t *scr);
static void fw_timer_cb(lv_timer_t *t);

static void fw_spawn_burst(lv_obj_t *scr) {
    // залп из верхней половины экрана
    float cx = 120.0f + (float)(rand() % 560);
    float cy = 90.0f + (float)(rand() % 110);
    // золото -> голубой -> розовый, по залпу
    uint32_t hex = (fw_bursts % 3 == 0) ? 0xFFD84D : ((fw_bursts % 3 == 1) ? 0x4DB8FF : 0xFF6B9D);
    for (int i = 0; i < 14 && n_parts < FW_MAX; i++) {
        float a = (float)i * 6.2831f / 14.0f + (float)(rand() % 100) / 200.0f;
        float sp = 1.2f + (float)(rand() % 100) / 90.0f;
        ESP_LOGI(TAG, "FW burst on scr=%p n=%d", (void*)scr, n_parts);
        lv_obj_t *led = lv_led_create(scr);
        lv_led_set_color(led, lv_color_hex(hex));
        lv_led_set_brightness(led, LV_LED_BRIGHT_MAX);
        lv_obj_set_size(led, 14, 14);
        lv_obj_set_pos(led, (int)cx, (int)cy);
        parts[n_parts].led = led;
        parts[n_parts].x = cx; parts[n_parts].y = cy;
        parts[n_parts].vx = sp * 3.0f * __builtin_cosf(a);
        parts[n_parts].vy = sp * 3.0f * __builtin_sinf(a) - 1.0f;
        parts[n_parts].life = parts[n_parts].maxlife = 34 + rand() % 14;
        n_parts++;
    }
}

static void fw_timer_cb(lv_timer_t *t) {
    (void)t;
    fw_frame++;
    if (fw_bursts < 3 && fw_frame == fw_bursts * 14) {
        fw_spawn_burst(lv_screen_active());
        fw_bursts++;
    }
    // бегучка по физическим LED (игра не идёт — шина свободна)
    if (fw_frame % 3 == 0) {
        write_arcade_leds((uint16_t)(1u << (fw_frame % 10)));
    }

    for (int i = 0; i < n_parts; i++) {
        fw_part_t *p = &parts[i];
        if (p->life <= 0) {
            continue;
        }
        p->vy += 0.22f;
        p->x += p->vx;
        p->y += p->vy;
        p->life--;
        lv_obj_set_pos(p->led, (int)p->x, (int)p->y);
        lv_led_set_brightness(p->led, (uint8_t)(LV_LED_BRIGHT_MAX * p->life / p->maxlife));
        if (p->life <= 0) {
            lv_obj_delete(p->led);
        }
    }
    if (fw_frame > 90) {
        write_arcade_leds(0x0000);
        for (int i = 0; i < n_parts; i++) {
            if (parts[i].life > 0) {
                lv_obj_delete(parts[i].led);
            }
        }
        n_parts = 0; fw_frame = 0; fw_bursts = 0;
        lv_timer_delete(fw_timer);
        fw_timer = NULL;
        ESP_LOGI(TAG, "fireworks done");
    }
}

void celebrate_fireworks(void) {
    if (fw_timer) {
        return; // уже летит
    }
    n_parts = 0; fw_frame = 0; fw_bursts = 0; fw_color = 0;
    ESP_LOGI(TAG, "BOOM scr=%p", (void*)lv_screen_active());
    // первый залп сразу, не ждём таймер
    fw_spawn_burst(lv_screen_active());
    fw_bursts = 1;
    fw_timer = lv_timer_create(fw_timer_cb, 35, NULL);
}

void levels_after_refresh(int gid) {
    if (score_secret_fresh(gid)) {
        celebrate_fireworks();
    }
}

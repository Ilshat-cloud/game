#ifndef UI_MAILBOX_H
#define UI_MAILBOX_H

#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

// Почтовый ящик игра (ядро 1) -> экран (ядро 0).
// Игра только КЛАДЁТ заявки, LVGL-таймер на ядре 0 их ЗАБИРАЕТ и рисует.
// Никаких lv_* вызовов с ядра игры.

// Цвета зеркала (совпадают с железом):
#define UI_MB_LED_ON  0xFFFFFF // белый — светодиод горит
#define UI_MB_BTN_ON  0x8B5CF6 // фиолетовый — кнопка нажата
#define UI_MB_OFF     0x1A1A26 // погашено (база плитки)

void ui_mb_init(void); // вызвать один раз до старта игр (уже под мьютексом LVGL)
void ui_mb_poll(void); // вызывать из LVGL-контекста (tick экрана / lv_timer)
void ui_mb_invalidate_mirror(void); // при входе на игровой экран, только из LVGL

// Заявки (можно звать с любого ядра, потокобезопасно):
void ui_mb_celebrate(void);          // салют на активном экране
void ui_mb_mirror_leds(uint16_t leds); // зеркало LED на круги led_1..led_10
void ui_mb_mirror_btns(uint16_t btns); // зеркало кнопок на круги led_1..led_10
void ui_mb_set_countdown(uint8_t value); // 3, 2, 1 = показать цифру; 0 = скрыть
bool ui_mb_is_countdown_hidden(void); // true, когда LVGL уже скрыл панель отсчёта

#ifdef __cplusplus
}
#endif

#endif // UI_MAILBOX_H

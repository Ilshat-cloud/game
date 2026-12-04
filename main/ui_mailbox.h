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

void ui_mb_init(void); // вызвать один раз до старта игр (уже под мьютексом LVGL)
void ui_mb_poll(void); // вызывать из LVGL-контекста (tick экрана / lv_timer)

// Заявка (можно звать с любого ядра, потокобезопасно):
void ui_mb_celebrate(void); // салют на активном экране

#ifdef __cplusplus
}
#endif

#endif // UI_MAILBOX_H

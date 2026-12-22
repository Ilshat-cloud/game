#ifndef LEGENDS_H
#define LEGENDS_H

#include <stdint.h>
#include <stddef.h>
#include "lvgl.h"
#include "games.h" // game_settings_t, GAME_STATE_*

#ifdef __cplusplus
extern "C" {
#endif

// Статическое описание игры: лежит во flash, в NVS не хранится.
typedef struct {
    const char *name; // короткое имя ("Соседи")
    const char *sub;  // подзаголовок ("Гаси пару вовремя")
    const char *goal; // цель одной строкой
    const char *how;  // правила (несколько строк через \n)
} game_legend_t;

// Легенда игр 2..13 из games.h; NULL для menu/reserved.
const game_legend_t *legend_for_game(int game_state_id);

// Полный текст для UI: имя, цель, правила + строка про текущий уровень
// (раунды/время берутся из уже применённых настроек).
void legend_describe(int game_id, int level, const game_settings_t *gs, char *buf, size_t len);

// Показать легенду: обновить EEZ-переменную, затем попробовать лейбл.
// Вызывать только из LVGL после lv_scr_load.
void ui_show_legend(lv_obj_t *scr, int game_id, int level, const game_settings_t *settings);

#ifdef __cplusplus
}
#endif

#endif // LEGENDS_H

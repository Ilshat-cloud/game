#ifndef CELEBRATE_H
#define CELEBRATE_H

#ifdef __cplusplus
extern "C" {
#endif

// Салют из искр на активном экране + бегучка по физическим LED.
// Вызывать только с LVGL-задачи (из экшенов) и только в MENU (игра не идёт).
void celebrate_fireworks(void);

// Проверить секретку игры gid (2..12): если только что открылась —
// пометить показанной в NVS и запустить салют. Вызывать после
// ui_levels_refresh() при входе на экран Levels.
void levels_after_refresh(int gid);

#ifdef __cplusplus
}
#endif

#endif

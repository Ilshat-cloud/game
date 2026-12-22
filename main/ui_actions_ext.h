#ifndef UI_ACTIONS_EXT_H
#define UI_ACTIONS_EXT_H

#ifdef __cplusplus
extern "C" {
#endif

// Обновлять только в LVGL-контексте или под блокировкой BSP.
// Вызывать после score_storage_init() и создания экранов UI.
void ui_refresh_points_all(void);

#ifdef __cplusplus
}
#endif

#endif // UI_ACTIONS_EXT_H

#ifndef SCORE_STORAGE_H
#define SCORE_STORAGE_H

#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SCORE_MAX_GAMES  11   // 11 playable games (id 2..12 in games.h)
#define SCORE_MAX_LEVELS 9     // 9 levels per game, as in HTML prototype

// Statuses from HTML prototype (thresholds in points)
typedef struct {
    int min_points;
    const char *emoji;   // utf-8, requires cyrillic font in LVGL!
    const char *name;
} status_def_t;

extern const status_def_t STATUSES[];
extern const int STATUSES_COUNT;

// RAM mirror of NVS data
typedef struct {
    uint32_t points;                              // total points
    uint8_t  unlocked[SCORE_MAX_GAMES];            // 1..9 open levels per game
    uint8_t  stars[SCORE_MAX_GAMES][SCORE_MAX_LEVELS]; // 0..3
} score_data_t;

extern score_data_t g_score;

// Init NVS + load (call once in app_main before ui_init)
void score_storage_init(void);
// Save whole struct to NVS (call after each finished round)
void score_storage_save(void);
// Full reset (for Settings screen "Сбросить прогресс")
void score_storage_reset(void);

// Helpers (pure RAM, no NVS access)
const status_def_t *score_current_status(uint32_t points);
int  score_game_index(int game_state_id); // GAME_STATE_* -> 0..10, -1 if menu
void score_add_result(int game_state_id, int level_1based, int stars_0_3, int points_earned);

#ifdef __cplusplus
}
#endif

#endif

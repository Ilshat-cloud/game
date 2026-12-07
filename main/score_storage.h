#ifndef SCORE_STORAGE_H
#define SCORE_STORAGE_H

#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SCORE_MAX_GAMES  12   // 12 playable games (id 2..13 in games.h)
#define SCORE_MAX_LEVELS 9     // 9 levels per game, + secret level 10

typedef struct {
    int min_points;
    const char *emoji;
    const char *name;
} status_def_t;

extern const status_def_t STATUSES[];
extern const int STATUSES_COUNT;

typedef struct {
    uint32_t points;
    uint8_t  unlocked[SCORE_MAX_GAMES];              // 1..9, 10 = secret open
    uint8_t  stars[SCORE_MAX_GAMES][SCORE_MAX_LEVELS]; // 0..3
    uint8_t  secret_seen[SCORE_MAX_GAMES];            // 0/1 салют уже показывали
} score_data_t;

extern score_data_t g_score;

void score_storage_init(void);
void score_storage_save(void);
void score_storage_reset(void);

const status_def_t *score_current_status(uint32_t points);
int  score_game_index(int game_state_id); // GAME_STATE_* -> 0..11, -1 if menu/reserved
void score_add_result(int game_state_id, int level_1based_10max, int stars_0_3, int points_earned);
// Суммарный счёт-интегратор по всем играм и уровням (для чипов очков в UI).
uint32_t score_total_points(void);
// Сессия текущей игры (ставится из экшенов, читается движком в GAME_OVER)
void score_session_begin(int game_state_id, int level_1_10);
void score_session_hits(uint32_t got, uint32_t total); // попадания из total
void score_session_avgms(uint32_t avg_ms);             // средняя реакция
void score_session_win(bool win);                      // победа/поражение
// true, если секретный уровень только что открылся (и помечаем показанным)
bool score_secret_fresh(int game_state_id);

#ifdef __cplusplus
}
#endif

#endif

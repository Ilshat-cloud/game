#include "score_storage.h"
#include "games.h"
#include "nvs_flash.h"
#include "nvs.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include <string.h>
#include <limits.h>
#include <stdlib.h>

#define NVS_NS "game_score"
#define NVS_KEY_BLOB "data_v3"
static const char *TAG = "score";

const status_def_t STATUSES[] = {
    {0, "", "Сонный Птенец"}, {400, "", "Медленный, но Гордый"},
    {1200, "", "Кнопочный Хомяк"}, {2400, "", "Реактивный Ёжик"},
    {4400, "", "Ловкий Пингвин"}, {7000, "", "Пятнистая Молния"},
    {11000, "", "Ниндзя Клика"}, {16000, "", "Повелитель Кнопок"},
    {24000, "", "Космический Рефлекс"}, {36000, "", "Легенда Реакции"},
    {50000, "", "Абсолютный Джедай Кнопок"},
};
const int STATUSES_COUNT = sizeof(STATUSES) / sizeof(STATUSES[0]);
score_data_t g_score;
static SemaphoreHandle_t s_mutex;
static bool s_nvs_ready;
static int s_sess_game;
static int s_sess_level = 1;
static uint32_t s_sess_id;
static score_last_result_t s_result;

static void score_defaults_locked(void);
static bool score_save_locked(void);
static void score_add_result_locked(int game, int level, int stars, uint32_t points);
static void score_finish_locked(uint32_t pct);
static uint32_t score_reaction_quality(uint32_t avg_ms);

static void score_defaults_locked(void) {
    memset(&g_score, 0, sizeof(g_score));
    for (int i = 0; i < SCORE_MAX_GAMES; i++) {
        g_score.unlocked[i] = 1;
    }
}

void score_storage_init(void) {
    s_mutex = xSemaphoreCreateMutex();
    if (s_mutex == NULL) {
        ESP_LOGE(TAG, "Cannot allocate score mutex");
        abort();
    }
    score_defaults_locked();
    esp_err_t err = nvs_flash_init();
    if (err != ESP_OK) {
        // Не стираем весь NVS автоматически: там могут быть чужие настройки.
        ESP_LOGE(TAG, "NVS init failed: %s; progress will not persist", esp_err_to_name(err));
        return;
    }
    s_nvs_ready = true;
    nvs_handle_t h;
    err = nvs_open(NVS_NS, NVS_READONLY, &h);
    if (err != ESP_OK) {
        ESP_LOGI(TAG, "No saved score: %s", esp_err_to_name(err));
        return;
    }
    size_t len = sizeof(g_score);
    err = nvs_get_blob(h, NVS_KEY_BLOB, &g_score, &len);
    if (err != ESP_OK || len != sizeof(g_score)) {
        score_defaults_locked();
        ESP_LOGI(TAG, "No valid v3 progress; starting fresh");
    } else {
        for (int i = 0; i < SCORE_MAX_GAMES; i++) {
            if (g_score.unlocked[i] < 1 || g_score.unlocked[i] > 10) {
                g_score.unlocked[i] = 1;
            }
            for (int j = 0; j < SCORE_MAX_LEVELS; j++) {
                if (g_score.stars[i][j] > 3) {
                    g_score.stars[i][j] = 0;
                }
            }
        }
    }
    nvs_close(h);
}

static bool score_save_locked(void) {
    if (!s_nvs_ready) {
        ESP_LOGE(TAG, "Progress not saved: NVS unavailable");
        return false;
    }
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NS, NVS_READWRITE, &h);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "nvs_open: %s", esp_err_to_name(err));
        return false;
    }
    err = nvs_set_blob(h, NVS_KEY_BLOB, &g_score, sizeof(g_score));
    if (err == ESP_OK) {
        err = nvs_commit(h);
    }
    nvs_close(h);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Progress not saved: %s", esp_err_to_name(err));
        return false;
    }
    return true;
}

void score_storage_save(void) {
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    score_save_locked();
    xSemaphoreGive(s_mutex);
}
void score_storage_reset(void) {
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    score_defaults_locked();
    score_save_locked();
    xSemaphoreGive(s_mutex);
}
void score_get_snapshot(score_data_t *out) {
    if (out == NULL) {
        return;
    }
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    *out = g_score;
    xSemaphoreGive(s_mutex);
}
uint32_t score_total_points(void) {
    uint32_t points;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    points = g_score.points;
    xSemaphoreGive(s_mutex);
    return points;
}
const status_def_t *score_current_status(uint32_t points) {
    const status_def_t *cur = &STATUSES[0];
    for (int i = 0; i < STATUSES_COUNT; i++) {
        if (points >= (uint32_t)STATUSES[i].min_points) {
            cur = &STATUSES[i];
        }
    }
    return cur;
}
int score_game_index(int id) {
    return id >= 2 && id <= 13 ? id - 2 : -1;
}
static void score_add_result_locked(int game, int level, int stars, uint32_t points) {
    int gi = score_game_index(game);
    if (gi < 0 || level < 1 || level > 10) {
        return;
    }
    if (UINT32_MAX - g_score.points < points) {
        g_score.points = UINT32_MAX;
    } else {
        g_score.points += points;
    }
    if (level <= 9) {
        if (stars > g_score.stars[gi][level - 1]) {
            g_score.stars[gi][level - 1] = (uint8_t)stars;
        }
        if (stars >= 1 && level == g_score.unlocked[gi] && g_score.unlocked[gi] < 10) {
            g_score.unlocked[gi]++;
        }
    }
    score_save_locked();
}
void score_add_result(int game, int level, int stars, int points) {
    if (stars < 0 || stars > 3 || points < 0) {
        return;
    }
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    score_add_result_locked(game, level, stars, (uint32_t)points);
    xSemaphoreGive(s_mutex);
}
void score_session_begin(int game, int level, uint32_t session_id) {
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    s_sess_game = game;
    s_sess_level = level;
    s_sess_id = session_id;
    memset(&s_result, 0, sizeof(s_result));
    xSemaphoreGive(s_mutex);
}
static void score_finish_locked(uint32_t pct) {
    if (!game_session_is_current(s_sess_id) || score_game_index(s_sess_game) < 0 ||
        s_sess_level < 1 || s_sess_level > 10) {
        return;
    }
    if (pct > 100) {
        pct = 100;
    }
    int stars = pct >= 80 ? 3 : pct >= 50 ? 2 : pct > 0 ? 1 : 0;
    uint32_t points = (uint32_t)s_sess_level * pct;
    score_add_result_locked(s_sess_game, s_sess_level, stars, points);
    if (!game_session_is_current(s_sess_id)) {
        return;
    }
    s_result.session_id = s_sess_id;
    s_result.game_id = s_sess_game;
    s_result.level = s_sess_level;
    s_result.stars = stars;
    s_result.points_earned = (int)points;
    s_result.ready = true;
}
void score_session_hits(uint32_t got, uint32_t total) {
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    s_result.kind = SCORE_RES_HITS;
    s_result.got = got;
    s_result.total = total;
    uint32_t pct = total ? (got >= total ? 100 : (uint32_t)(((uint64_t)got * 100) / total)) : 0;
    score_finish_locked(pct);
    xSemaphoreGive(s_mutex);
}
static uint32_t score_reaction_quality(uint32_t avg_ms) {
    if (avg_ms <= GAME_REACTION_FAST_MS) {
        return 100;
    }
    if (avg_ms >= GAME_REACTION_SLOW_MS) {
        return 1;
    }
    return 1u + ((GAME_REACTION_SLOW_MS - avg_ms) * 99u +
                 (GAME_REACTION_SLOW_MS - GAME_REACTION_FAST_MS) / 2u) /
                (GAME_REACTION_SLOW_MS - GAME_REACTION_FAST_MS);
}
void score_session_avgms(uint32_t avg_ms) {
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    s_result.kind = SCORE_RES_AVGMS;
    s_result.avg_ms = avg_ms;
    score_finish_locked(score_reaction_quality(avg_ms));
    xSemaphoreGive(s_mutex);
}
void score_session_flash(uint32_t got, uint32_t total, uint32_t avg_ms) {
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    s_result.kind = (total && got >= total) ? SCORE_RES_AVGMS : SCORE_RES_HITS;
    s_result.got = got;
    s_result.total = total;
    s_result.avg_ms = avg_ms;
    uint32_t quality = score_reaction_quality(avg_ms);
    uint32_t counted = got > total ? total : got;
    uint32_t pct = total ? (uint32_t)(((uint64_t)counted * quality + total - 1) / total) : 0;
    score_finish_locked(pct);
    xSemaphoreGive(s_mutex);
}
void score_session_win(bool win) {
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    s_result.kind = SCORE_RES_WIN;
    s_result.win = win;
    score_finish_locked(win ? 100 : 0);
    xSemaphoreGive(s_mutex);
}
bool score_result_ready(void) {
    bool ready;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    ready = s_result.ready;
    xSemaphoreGive(s_mutex);
    return ready;
}
bool score_result_take(score_last_result_t *out) {
    bool ready;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    ready = s_result.ready;
    if (ready && out != NULL) {
        *out = s_result;
    }
    s_result.ready = false;
    xSemaphoreGive(s_mutex);
    return ready;
}
void score_result_clear(void) {
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    s_result.ready = false;
    xSemaphoreGive(s_mutex);
}
bool score_secret_fresh(int game) {
    int gi = score_game_index(game);
    if (gi < 0) {
        return false;
    }
    bool fresh = false;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (g_score.unlocked[gi] >= 10 && !g_score.secret_seen[gi]) {
        g_score.secret_seen[gi] = 1;
        score_save_locked();
        fresh = true;
    }
    xSemaphoreGive(s_mutex);
    return fresh;
}

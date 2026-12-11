#include "score_storage.h"
#include "nvs_flash.h"
#include "nvs.h"
#include "esp_log.h"
#include <string.h>

static const char *TAG = "score";
#define NVS_NS "game_score"
#define NVS_KEY_BLOB "data_v3" // v3: 12 игр (добавлен Ритм gid 13)
#define NVS_KEY_SEEN "seen_v1"   // секретки отдельно: старые сейвы не ломаются
#define NVS_KEY_POINTS "points"

const status_def_t STATUSES[] = {
    {0,     "", "Сонный Птенец"},
    {400,   "", "Медленный, но Гордый"},
    {1200,  "", "Кнопочный Хомяк"},
    {2400,  "", "Реактивный Ёжик"},
    {4400,  "", "Ловкий Пингвин"},
    {7000,  "", "Пятнистая Молния"},
    {11000, "", "Ниндзя Клика"},
    {16000, "", "Повелитель Кнопок"},
    {24000, "", "Космический Рефлекс"},
    {36000, "", "Легенда Реакции"},
    {50000, "", "Абсолютный Джедай Кнопок"},
};
const int STATUSES_COUNT = sizeof(STATUSES) / sizeof(STATUSES[0]);

score_data_t g_score;

// Прототипы локальных функций (реализация ниже)
static void score_defaults(void);
static void score_session_finish(uint32_t pct_0_100);

static void score_defaults(void) {
    g_score.points = 0;
    for (int i = 0; i < SCORE_MAX_GAMES; i++) {
        g_score.unlocked[i] = 1;
        g_score.secret_seen[i] = 0;
        for (int l = 0; l < SCORE_MAX_LEVELS; l++)
            g_score.stars[i][l] = 0;
    }
}

void score_storage_init(void) {
    score_defaults();

    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_LOGW(TAG, "NVS partition truncated, erasing...");
        ESP_ERROR_CHECK(nvs_flash_erase());
        ESP_ERROR_CHECK(nvs_flash_init());
    }

    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) != ESP_OK) {
        ESP_LOGI(TAG, "No NVS namespace yet, using defaults");
        return;
    }
    size_t len = sizeof(g_score);
    if ((nvs_get_blob(h, NVS_KEY_BLOB, &g_score, &len) != ESP_OK) || (len != sizeof(g_score))) {
        // Нет актуального сейва (или формат сменился) — чистый сброс, без миграций
        score_defaults();
        ESP_LOGI(TAG, "No v3 blob, fresh start");
    } else {
        ESP_LOGI(TAG, "Loaded score: points=%lu", (unsigned long)g_score.points);
        for (int i = 0; i < SCORE_MAX_GAMES; i++) {
            if (g_score.unlocked[i] < 1) {
                g_score.unlocked[i] = 1;
            }
            if (g_score.unlocked[i] > 10) {
                g_score.unlocked[i] = 10;
            }
        }
    }
    size_t slen = sizeof(g_score.secret_seen);
    if (nvs_get_blob(h, NVS_KEY_SEEN, g_score.secret_seen, &slen) != ESP_OK || slen != sizeof(g_score.secret_seen)) {
        memset(g_score.secret_seen, 0, sizeof(g_score.secret_seen));
    }
    nvs_close(h);
}

void score_storage_save(void) {
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) != ESP_OK) {
        return;
    }
    ESP_ERROR_CHECK(nvs_set_blob(h, NVS_KEY_BLOB, &g_score, sizeof(g_score)));
    ESP_ERROR_CHECK(nvs_set_blob(h, NVS_KEY_SEEN, g_score.secret_seen, sizeof(g_score.secret_seen)));
    ESP_ERROR_CHECK(nvs_set_u32(h, NVS_KEY_POINTS, g_score.points));
    ESP_ERROR_CHECK(nvs_commit(h));
    nvs_close(h);
}

void score_storage_reset(void) {
    score_defaults();
    score_storage_save();
}

const status_def_t *score_current_status(uint32_t points) {
    const status_def_t *cur = &STATUSES[0];
    for (int i = 0; i < STATUSES_COUNT; i++)
        if (points >= (uint32_t)STATUSES[i].min_points) {
            cur = &STATUSES[i];
        }
    return cur;
}

int score_game_index(int game_state_id) {
    if ((game_state_id < 2) || (game_state_id > 13)) {
        return -1;
    }
    return game_state_id - 2;
}

void score_add_result(int game_state_id, int level_1based_10max, int stars_0_3, int points_earned) {
    int gi = score_game_index(game_state_id);
    if (gi < 0) {
        return;
    }
    if (level_1based_10max == 10) {
        g_score.points += points_earned; // секретка: только очки
        score_storage_save();
        return;
    }
    int level_1based = level_1based_10max;
    if (level_1based < 1) {
        level_1based = 1;
    }
    if (level_1based > 9) {
        level_1based = 9;
    }
    g_score.points += points_earned;
    uint8_t *st = &g_score.stars[gi][level_1based - 1];
    if (stars_0_3 > *st) {
        *st = (uint8_t)stars_0_3;
    }
    // Следующий уровень — только с 2+ звёзд; 9-й с 2+ открывает секретку (10)
    if (stars_0_3 >= 2) {
        if (level_1based >= g_score.unlocked[gi] && g_score.unlocked[gi] < 9) {
            g_score.unlocked[gi]++;
        }
        else if (level_1based == 9 && g_score.unlocked[gi] == 9) {
            g_score.unlocked[gi] = 10;
        }
    }
    score_storage_save();
}

static int s_sess_game = 0;
static int s_sess_level = 1;

// Последний результат для экрана Result. Пишет ядро 1, читает UI-таймер ядра 0.
static volatile bool s_res_ready = false;
static score_last_result_t s_last_res;

void score_session_begin(int game_id_2_12, int level_1_10) {
    s_sess_game = game_id_2_12;
    s_sess_level = (level_1_10 < 1) ? 1 : (level_1_10 > 10 ? 10 : level_1_10);
    s_res_ready = false; // новая игра — старый результат уже не показываем
}

bool score_result_ready(void) {
    return s_res_ready;
}

bool score_result_take(score_last_result_t *out) {
    if (!s_res_ready) {
        return false;
    }
    if (out != NULL) {
        *out = s_last_res;
    }
    s_res_ready = false;
    return true;
}

void score_result_clear(void) {
    s_res_ready = false;
}

static void score_session_finish(uint32_t pct_0_100) {
    if ((s_sess_game < 2) || (s_sess_game > 13)) {
        return;
    }
    if (pct_0_100 > 100) {
        pct_0_100 = 100;
    }
    int stars;
    if (pct_0_100 >= 80) {
        stars = 3;
    } else if (pct_0_100 >= 50) {
        stars = 2;
    } else if (pct_0_100 > 0) {
        stars = 1;
    } else {
        stars = 0; // ноль за ноль: пустая игра не даёт ничего
    }
    // Очки масштабируются уровнем: максимум = 100 * уровень
    // (ур.1 -> до 100, ур.9 -> до 900, секретный 10 -> до 1000).
    // Интегратор g_score.points суммирует их по всем играм.
    uint32_t points = (uint32_t)s_sess_level * pct_0_100;
    score_add_result(s_sess_game, s_sess_level, stars, (int)points);
    // Кладем итог для экрана Result (читает UI-таймер на ядре 0)
    s_last_res.game_id = s_sess_game;
    s_last_res.level = s_sess_level;
    s_last_res.stars = stars;
    s_last_res.points_earned = (int)points;
    // kind/got/total/avg_ms/win уже положены вызывающей score_session_* функцией
    s_res_ready = true;
}

void score_session_hits(uint32_t got, uint32_t total) {
    s_last_res.kind = SCORE_RES_HITS;
    s_last_res.got = got;
    s_last_res.total = total;
    score_session_finish(total ? (got * 100) / total : 0);
}

void score_session_avgms(uint32_t avg_ms) {
    s_last_res.kind = SCORE_RES_AVGMS;
    s_last_res.avg_ms = avg_ms;
    s_last_res.got = 0;
    s_last_res.total = 0;
    score_session_finish(avg_ms <= 250 ? 100 : (avg_ms <= 400 ? 70 : 40));
}

void score_session_win(bool win) {
    s_last_res.kind = SCORE_RES_WIN;
    s_last_res.win = win;
    score_session_finish(win ? 100 : 15);
}

// true один раз — когда секрет только что открылся (салют уже можно)
uint32_t score_total_points(void) {
    return g_score.points;
}

bool score_secret_fresh(int game_state_id) {
    int gi = score_game_index(game_state_id);
    if (gi < 0) {
        return false;
    }
    if (g_score.unlocked[gi] >= 10 && !g_score.secret_seen[gi]) {
        g_score.secret_seen[gi] = 1;
        score_storage_save();
        return true;
    }
    return false;
}

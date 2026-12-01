#include "score_storage.h"
#include "nvs_flash.h"
#include "nvs.h"
#include "esp_log.h"
#include <string.h>

static const char *TAG = "score";
#define NVS_NS "game_score"
#define NVS_KEY_BLOB "data_v1"
#define NVS_KEY_POINTS "points" // fallback if blob absent (old versions)

const status_def_t STATUSES[] = {
    {0,     "", "Сонный Птенец"},
    {200,   "", "Медленный, но Гордый"},
    {600,   "", "Кнопочный Хомяк"},
    {1200,  "", "Реактивный Ёжик"},
    {2200,  "", "Ловкий Пингвин"},
    {3500,  "", "Пятнистая Молния"},
    {5500,  "", "Ниндзя Клика"},
    {8000,  "", "Повелитель Кнопок"},
    {12000, "", "Космический Рефлекс"},
    {18000, "", "Легенда Реакции"},
    {25000, "", "Абсолютный Джедай Кнопок"},
};
const int STATUSES_COUNT = sizeof(STATUSES) / sizeof(STATUSES[0]);

score_data_t g_score;

static void score_defaults(void) {
    g_score.points = 0;
    for (int i = 0; i < SCORE_MAX_GAMES; i++) {
        g_score.unlocked[i] = 1;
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
    if (nvs_get_blob(h, NVS_KEY_BLOB, &g_score, &len) != ESP_OK || len != sizeof(g_score)) {
        // fallback: only points stored
        uint32_t p = 0;
        if (nvs_get_u32(h, NVS_KEY_POINTS, &p) == ESP_OK) {
            g_score.points = p;
            ESP_LOGI(TAG, "Loaded legacy points=%lu", (unsigned long)p);
        } else {
            ESP_LOGI(TAG, "No saved score, defaults");
        }
    } else {
        ESP_LOGI(TAG, "Loaded score: points=%lu", (unsigned long)g_score.points);
        // sanitize after firmware update
        for (int i = 0; i < SCORE_MAX_GAMES; i++) {
            if (g_score.unlocked[i] < 1) g_score.unlocked[i] = 1;
            if (g_score.unlocked[i] > 9) g_score.unlocked[i] = 9;
        }
    }
    nvs_close(h);
}

void score_storage_save(void) {
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) != ESP_OK) return;
    ESP_ERROR_CHECK(nvs_set_blob(h, NVS_KEY_BLOB, &g_score, sizeof(g_score)));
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
        if (points >= (uint32_t)STATUSES[i].min_points) cur = &STATUSES[i];
    return cur;
}

// games.h: MENU=0, RESERVED=1, NEIGHBOR=2 ... PILOT=12 -> index 0..10
int score_game_index(int game_state_id) {
    if (game_state_id < 2 || game_state_id > 12) return -1;
    return game_state_id - 2;
}

void score_add_result(int game_state_id, int level_1based, int stars_0_3, int points_earned) {
    int gi = score_game_index(game_state_id);
    if (gi < 0) return;
    if (level_1based < 1) level_1based = 1;
    if (level_1based > 9) level_1based = 9;
    g_score.points += points_earned;
    uint8_t *st = &g_score.stars[gi][level_1based - 1];
    if (stars_0_3 > *st) *st = (uint8_t)stars_0_3;
    // Следующий уровень открывается только с 2+ звёзд (1 звезда = переиграй)
    if (stars_0_3 >= 2 && level_1based >= g_score.unlocked[gi] && g_score.unlocked[gi] < 9)
        g_score.unlocked[gi]++;
    score_storage_save();
}

#include "actions.h"
#include "esp_log.h"
#include "ui.h"
#include <string.h>
#include "vars.h"
#include "games.h"
#include "score_storage.h"
#include "images.h"

extern game_state_t current_game;
extern game_settings_t game_settings; // Настройки игры по умолчанию
int game_id=0;
static int s_level = 1; // выбранный уровень 1..9
char legend_of_game[200] = { 0 };
char metrics[100] = { 0 };

const char *get_var_metrics() {
    return metrics;
}

void set_var_metrics(const char *value) {
    strncpy(metrics, value, sizeof(metrics) / sizeof(char));
    metrics[sizeof(metrics) / sizeof(char) - 1] = 0;
}

const char *get_var_legend_of_game() {
    return legend_of_game;
}

void set_var_legend_of_game(const char *value) {
    strncpy(legend_of_game, value, sizeof(legend_of_game) / sizeof(char));
    legend_of_game[sizeof(legend_of_game) / sizeof(char) - 1] = 0;
}
void ui_levels_refresh(int gid);


void action_game_start(lv_event_t * e){
    game_id = (int)lv_event_get_user_data(e);
    s_level = 1;
    //TODO получили номер игры и запустили соответствующую функцию игры
    ESP_LOGI("UI_ACTIONS", "Starting game with ID: %d", game_id);
    // Закидываем описание в зависимости от ID игры через твою функцию set_var_legend_of_game
    switch (game_id) {
        case 2: // GAME_STATE_NEIGHBOR_QUENCH
            set_var_legend_of_game("Гашение соседей:\nГасите соседние ячейки, чтобы полностью выровнять игровое поле.");
            break;
        case 3: // GAME_STATE_FLASH
            set_var_legend_of_game("Вспышка:\nРеагируйте мгновенно на световую вспышку!");
            break;
        case 4: // GAME_STATE_SIMON
            set_var_legend_of_game("Память (Simon):\nВнимательно следите и повторяйте заученную комбинацию.");
            break;
        case 5: // GAME_STATE_WHACK_MOLE
            set_var_legend_of_game("Бей крота:\nУспевайте нажимать на загорающиеся элементы быстрее, чем они погаснут.");
            break;
        case 6: // GAME_STATE_CANDLE_SHOOT
            set_var_legend_of_game("Меняй свечу:\nУспейте заменить свечу на новую, пока старая полностью не прогорела!");
            break;
        case 7: // GAME_STATE_SECRET_CODE
            set_var_legend_of_game("Тайный код:\nВзломайте секретную комбинацию (Mastermind) за минимальное число попыток.");
            break;
        case 8: // GAME_STATE_MIRROR
            set_var_legend_of_game("Зеркальное отражение:\nПовторяйте зеркальные движения или световые паттерны в ответ.");
            break;
        case 9: // GAME_STATE_TRAFFIC_LIGHT
            set_var_legend_of_game("Светофор:\nНажимайте на зеленый свет и вовремя останавливайтесь на красный (Go/No-Go).");
            break;
        case 10: // GAME_STATE_ELECTRIC_CIRCUIT
            set_var_legend_of_game("Электрическая цепь:\nВыстройте правильный паттерн соединения для подачи питания.");
            break;
        case 11: // GAME_STATE_WAVE_CHASE
            set_var_legend_of_game("Погоня за волной:\nУспевайте вовремя следовать за быстро движущейся световой волной.");
            break;
        case 12: // GAME_STATE_PILOT_NAVIGATOR
            set_var_legend_of_game("Штурман и Пилот:\nИгра на идеальную координацию действий и скорость.");
            break;
        default:
            set_var_legend_of_game("Что-то пошло не так. Неизвестная игра. Нажмите назад, чтобы вернуться в меню.");
            break;
    }
    // objects.ui_label_legend УДАЛЁН из проекта — показ выключен.
    // Текст легенды уже лежит в варе (set_var выше).
    // Как вернуть показ: в EEZ дай лейблу легенды Name=legend_label,
    // Generate, раскомментируй строку ниже:
    // lv_label_set_text(objects.legend_label, get_var_legend_of_game());
    ui_levels_refresh(game_id);
    lv_scr_load(objects.levels);

}
// Экран Settings удалён из проекта — экшен оставлен пустым для линковщика.
void action_change_screen_to_settings(lv_event_t * e){
    (void)e;
    ESP_LOGI("UI_ACTIONS", "settings screen removed");
}
void action_back_to_main_window(lv_event_t * e){
    lv_scr_load(objects.main);

}


// Настройка сложности из УРОВНЯ. Формулы — твои, из слайдерной версии.
void apply_settings_from_level(int gid, int level) {
    if (level < 1) level = 1;
    if (level > 9) level = 9;
    int32_t rounds_val   = 5 + level;
    int32_t speed_val    = (level * 100) / 9;
    int32_t duration_val = (level * 100) / 9;
    if (rounds_val < 1)   rounds_val = 1;
    if (speed_val < 1)    speed_val = 1;
    if (duration_val < 1) duration_val = 1;
    game_settings.rounds = (rounds_val > 255) ? 255 : (uint8_t)rounds_val;
    game_settings.frequency_ms = 1000U - ((uint32_t)speed_val * 990U) / 100U;
    game_settings.game_duriation_sec = ((uint32_t)duration_val * 120U) / 100U;
    uint32_t dd = (uint32_t)(((level - 1) * 100) / 8);
    switch (gid) {
        case GAME_STATE_CANDLE_SHOOT:
            game_settings.difficulty_level1 = 3000U - (dd * 2200U) / 100U;
            break;
        case GAME_STATE_SECRET_CODE:
            game_settings.difficulty_level1 = 2U + (dd * 3U) / 100U;
            game_settings.difficulty_level2 = 8U - (dd * 6U) / 100U;
            break;
        case GAME_STATE_TRAFFIC_LIGHT:
            game_settings.difficulty_level1 = 2500U - (dd * 1800U) / 100U;
            break;
        case GAME_STATE_MIRROR:
            game_settings.difficulty_level1 = 2U + (dd * 3U) / 100U;
            break;
        case GAME_STATE_ELECTRIC_CIRCUIT:
            game_settings.difficulty_level1 = 3U + (dd * 4U) / 100U;
            break;
        case GAME_STATE_WAVE_CHASE:
            game_settings.difficulty_level1 = 1U + (dd * 5U) / 100U;
            game_settings.difficulty_level2 = 3U - (dd * 2U) / 100U;
            break;
        case GAME_STATE_PILOT_NAVIGATOR:
            game_settings.difficulty_level1 = 4000U - (dd * 2500U) / 100U;
            game_settings.difficulty_level2 = 1800U - (dd * 1200U) / 100U;
            break;
        default:
            game_settings.difficulty_level1 = dd;
            game_settings.difficulty_level2 = dd;
            break;
    }
    ESP_LOGI("UI_ACTIONS",
             "Game ID %d level %d settings saved: rounds=%u, freq_ms=%lu, dur_sec=%lu, diff1=%lu, diff2=%lu",
             gid, level,
             game_settings.rounds,
             (unsigned long)game_settings.frequency_ms,
             (unsigned long)game_settings.game_duriation_sec,
             (unsigned long)game_settings.difficulty_level1,
             (unsigned long)game_settings.difficulty_level2);
}

// Обновление кругов Levels из NVS. Без имён объектов: круги 104x104 ищутся
// перебором детей активного экрана. Нужно только имя картинок из ui/images.h:
// ПРОВЕРЬ: img_star_on_20 / img_star_off_20 (иначе поправь 2 слова ниже).
static void levels_refresh_timer(lv_timer_t *t) {
    int gid = (int)(intptr_t)lv_timer_get_user_data(t);
    int gi = score_game_index(gid);
    if (gi < 0) return;
    uint8_t unlocked = g_score.unlocked[gi];
    if (unlocked < 1) unlocked = 1;
    if (unlocked > 9) unlocked = 9;
    lv_obj_t *scr = lv_screen_active();
    lv_obj_t *circles[9];
    int n = 0;
    uint32_t nc = lv_obj_get_child_count(scr);
    for (uint32_t i = 0; i < nc && n < 9; i++) {
        lv_obj_t *c = lv_obj_get_child(scr, i);
        if (lv_obj_get_width(c) == 104 && lv_obj_get_height(c) == 104) circles[n++] = c;
    }
    for (int li = 0; li < n; li++) {
        int lv = li + 1;
        bool open = (lv <= unlocked);
        uint8_t nstars = open ? g_score.stars[gi][li] : 0;
        if (nstars > 3) nstars = 3;
        lv_obj_t *imgs[4];
        int m = 0;
        uint32_t cc = lv_obj_get_child_count(circles[li]);
        for (uint32_t i = 0; i < cc && m < 4; i++) {
            lv_obj_t *w = lv_obj_get_child(circles[li], i);
            if (lv_obj_check_type(w, &lv_image_class)) imgs[m++] = w;
        }
        int si = 0;
        for (int k = 0; k < m; k++) {
            if (m == 4 && k == 0) {
                if (open) lv_obj_add_flag(imgs[k], LV_OBJ_FLAG_HIDDEN);
                else lv_obj_clear_flag(imgs[k], LV_OBJ_FLAG_HIDDEN);
            } else {
                lv_image_set_src(imgs[k], (si < nstars) ? &img_star_on_20 : &img_star_off_20);
                si++;
            }
        }
    }
}

void ui_levels_refresh(int gid) {
    lv_timer_t *t = lv_timer_create(levels_refresh_timer, 350, (void *)(intptr_t)gid);
    lv_timer_set_repeat_count(t, 1);
}

// Выбор уровня на экране Levels (userData кнопки = 1..9)
void action_level_select(lv_event_t * e){
    int lv = (int)(intptr_t)lv_event_get_user_data(e);
    if (lv < 1 || lv > 9) return;
    int gi = score_game_index(game_id);
    if (gi >= 0 && lv > g_score.unlocked[gi]) {
        ESP_LOGI("UI_ACTIONS", "level %d locked", lv);
        return;
    }
    s_level = lv;
    apply_settings_from_level(game_id, s_level);
    current_game = (game_state_t)game_id;
    lv_scr_load(objects.game);
}

// Кнопка "Ещё раз" на экране Result
void action_retry_level(lv_event_t * e) {
    (void)e;
    apply_settings_from_level(game_id, s_level);
    current_game = (game_state_t)game_id;
    lv_scr_load(objects.game);
}

// Кнопка "Следующий раунд" на экране Result
void action_continue_to_levels(lv_event_t * e) {
    (void)e;
    current_game = GAME_STATE_MENU;
    ui_levels_refresh(game_id);
    lv_scr_load(objects.levels);
}

// Функция для кнопки "Старт" (вызывается из интерфейса)
void action_start_selected_game(lv_event_t * e) {
    (void)e;
    apply_settings_from_level(game_id, s_level);
    current_game = (game_state_t)game_id;
}
// Функция для кнопки "Стоп / Пауза" (вызывается из интерфейса)
void action_stop_current_game(lv_event_t * e) {
    //Возвращаем в меню ожидания
    current_game = GAME_STATE_MENU; 
}
#include "actions.h"
#include <stdio.h>
#include <string.h>
#include "esp_log.h"
#include "ui.h"
#include "vars.h"
#include "games.h"
#include "score_storage.h"
#include "images.h"
#include "celebrate.h"
#include "legends.h"
#include "ui_mailbox.h"
#include "ui_actions_ext.h"

static game_settings_t game_settings;
static uint32_t s_ui_session = 0;
static lv_timer_t *s_game_ui_timer = NULL;
int game_id=0;
static int s_level = 1; // выбранный уровень 1..10 (10 = секретный)
char legend_of_game[768] = { 0 };
char metrics[100] = { 0 };
char points_text[64] = { 0 }; // буфер переменной points_text из EEZ (чипы очков)
char status_text[96] = { 0 }; // буфер переменной status_text из EEZ (статус игрока)
char result_note[96] = { 0 };  // буфер переменной result_note из EEZ (metrics_ms на экране result)
char result_score[96] = { 0 }; // буфер переменной result_score из EEZ (metrics_points на экране result)
// Прототипы локальных функций (реализация ниже)
static void apply_settings_from_level(int gid, int level);
static void ui_levels_refresh(int gid);
// Блокировка Старт/Стоп + экран Result (game over)
static void ui_update_game_buttons(bool running);
static void ensure_game_ui_timer(void);
static void game_ui_timer_cb(lv_timer_t *t);
static void ui_show_game_result(const score_last_result_t *r);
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

const char *get_var_points_text() {
    return points_text;
}

void set_var_points_text(const char *value) {
    strncpy(points_text, value, sizeof(points_text) / sizeof(char));
    points_text[sizeof(points_text) / sizeof(char) - 1] = '\0';
}

const char *get_var_status_text(void) {
    return status_text;
}

void set_var_status_text(const char *value) {
    if (value == NULL) {
        status_text[0] = '\0';
        return;
    }
    strncpy(status_text, value, sizeof(status_text) - 1);
    status_text[sizeof(status_text) - 1] = '\0';
}

void set_var_legend_of_game(const char *value) {
    strncpy(legend_of_game, value, sizeof(legend_of_game) / sizeof(char));
    legend_of_game[sizeof(legend_of_game) / sizeof(char) - 1] = 0;
}

// --- Переменные экрана Result (к ним привязаны metrics_ms / metrics_points) ---
// screens.c (tick_screen_result) вызывает get_var_result_score/get_var_result_note,
// поэтому они обязаны существовать, иначе undefined reference на линковке.
const char *get_var_result_note(void) {
    return result_note;
}

void set_var_result_note(const char *value) {
    if (value == NULL) {
        result_note[0] = 0;
        return;
    }
    strncpy(result_note, value, sizeof(result_note) - 1);
    result_note[sizeof(result_note) - 1] = 0;
}

const char *get_var_result_score(void) {
    return result_score;
}

void set_var_result_score(const char *value) {
    if (value == NULL) {
        result_score[0] = 0;
        return;
    }
    strncpy(result_score, value, sizeof(result_score) - 1);
    result_score[sizeof(result_score) - 1] = 0;
}

void action_game_start(lv_event_t * e){
    game_id = (int)(intptr_t)lv_event_get_user_data(e);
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
        case 13: // GAME_STATE_RHYTHM
            set_var_legend_of_game("Ритм:\nДержи такт: жми вспыхнувшую кнопку в окно удара, молчи в паузе.");
            break;
        default:
            set_var_legend_of_game("Что-то пошло не так. Неизвестная игра. Нажмите назад, чтобы вернуться в меню.");
            break;
    }
    // Полная легенда показывается при выборе уровня (ui_show_legend).
    ui_levels_refresh(game_id); // Звёзды и замки до показа экрана.
    lv_scr_load(objects.levels);
    levels_after_refresh(game_id);

}
// Экран Settings удалён из проекта — экшен оставлен пустым для линковщика.
void action_change_screen_to_settings(lv_event_t * e){
    (void)e;
    ESP_LOGI("UI_ACTIONS", "settings screen removed");
}
void action_back_to_main_window(lv_event_t * e){
    (void)e;
    ui_mb_set_countdown(0);
    lv_scr_load(objects.main);
    ui_refresh_points_all();
    ensure_game_ui_timer();
}


// Настройка сложности из УРОВНЯ: все параметры каждой игры задаются явно и независимо.
static void apply_settings_from_level(int gid, int level) {
    if (level < 1) {
        level = 1;
    }
    if (level > 10) {
        level = 10; // 10 = секретный
    }
    uint32_t level_step = (uint32_t)(level - 1); // 0..9 для уровней 1..10
    uint32_t default_reaction_ms = GAME_REACTION_SLOW_MS -
        ((GAME_REACTION_SLOW_MS - GAME_REACTION_FAST_MS) * level_step) / 9u;
    int32_t rounds_val   = 5 + level;
    int32_t duration_val = (level * 100) / 9;
    if (rounds_val < 1) {
        rounds_val = 1;
    }
    if (duration_val < 1) {
        duration_val = 1;
    }
    uint8_t default_rounds = (rounds_val > 255) ? 255 : (uint8_t)rounds_val;
    uint32_t default_duration_sec = ((uint32_t)duration_val * 120U) / 100U;
    uint32_t dd = (level_step * 100U) / 9U;
    if (dd > 100) {
        dd = 100;
    }

    switch (gid) {
        case GAME_STATE_NEIGHBOR_QUENCH:
            game_settings.rounds = default_rounds;
            game_settings.frequency_ms = GAME_BUTTON_POLL_MS;
            game_settings.reaction_ms = default_reaction_ms;
            game_settings.game_duriation_sec = default_duration_sec;
            game_settings.difficulty_level1 = dd;
            game_settings.difficulty_level2 = dd;
            break;

        case GAME_STATE_FLASH:
            // Фиксированное число вспышек на уровень (30), меняется только окно реакции.
            game_settings.rounds = 30;
            game_settings.frequency_ms = GAME_BUTTON_POLL_MS;
            game_settings.reaction_ms = default_reaction_ms;
            game_settings.game_duriation_sec = default_duration_sec;
            game_settings.difficulty_level1 = dd;
            game_settings.difficulty_level2 = dd;
            break;

        case GAME_STATE_SIMON:
            game_settings.rounds = default_rounds;
            game_settings.frequency_ms = GAME_BUTTON_POLL_MS;
            game_settings.reaction_ms = default_reaction_ms;
            game_settings.game_duriation_sec = default_duration_sec;
            game_settings.difficulty_level1 = dd;
            game_settings.difficulty_level2 = dd;
            break;

        case GAME_STATE_WHACK_MOLE:
            game_settings.rounds = default_rounds;
            game_settings.frequency_ms = GAME_BUTTON_POLL_MS;
            game_settings.reaction_ms = default_reaction_ms;
            game_settings.game_duriation_sec = default_duration_sec;
            game_settings.difficulty_level1 = dd;
            game_settings.difficulty_level2 = dd;
            break;

        case GAME_STATE_CANDLE_SHOOT:
            // Время тления свечи: от 2000 мс (уровень 1) до 400 мс (уровень 10).
            game_settings.rounds = 11;
            game_settings.frequency_ms = GAME_BUTTON_POLL_MS;
            game_settings.reaction_ms = default_reaction_ms;
            game_settings.game_duriation_sec = 30;
            game_settings.difficulty_level1 = 2000U - ((2000U - 400U) * level_step) / 9U;
            game_settings.difficulty_level2 = 0;
            break;

        case GAME_STATE_SECRET_CODE:
            game_settings.rounds = default_rounds;
            game_settings.frequency_ms = GAME_BUTTON_POLL_MS;
            game_settings.reaction_ms = default_reaction_ms;
            game_settings.game_duriation_sec = 80;
            game_settings.difficulty_level1 = 2U + (dd * 3U) / 100U;
            game_settings.difficulty_level2 = 8U - (dd * 6U) / 100U;
            break;

        case GAME_STATE_MIRROR:
            // Окно реакции: от 1500 мс (уровень 1) до 500 мс (уровень 10) в difficulty_level1;
            // reaction_ms оставляем в [GAME_REACTION_FAST_MS..GAME_REACTION_SLOW_MS] для проверки game_request_start().
            game_settings.rounds = default_rounds;
            game_settings.frequency_ms = GAME_BUTTON_POLL_MS;
            game_settings.reaction_ms = default_reaction_ms;
            game_settings.game_duriation_sec = default_duration_sec;
            game_settings.difficulty_level1 = 1500U - ((1500U - 500U) * level_step) / 9U;
            game_settings.difficulty_level2 = 0;
            break;

        case GAME_STATE_TRAFFIC_LIGHT:
            game_settings.rounds = default_rounds;
            game_settings.frequency_ms = GAME_BUTTON_POLL_MS;
            game_settings.reaction_ms = default_reaction_ms;
            game_settings.game_duriation_sec = default_duration_sec;
            game_settings.difficulty_level1 = default_reaction_ms;
            game_settings.difficulty_level2 = 0;
            break;

        case GAME_STATE_ELECTRIC_CIRCUIT:
            game_settings.rounds = default_rounds;
            game_settings.frequency_ms = GAME_BUTTON_POLL_MS;
            game_settings.reaction_ms = default_reaction_ms;
            game_settings.game_duriation_sec = 80;
            game_settings.difficulty_level1 = 3U + (dd * 4U) / 100U;
            game_settings.difficulty_level2 = 0;
            break;

        case GAME_STATE_WAVE_CHASE:
            // diff1: начальная скорость шага (500 мс на 1 уровне -> 30 мс на 10);
            // внутри уровня волна ускоряется от diff1 до 30 мс к 20-му раунду.
            // diff2: ширина волны (3..1).
            game_settings.rounds = 20;
            game_settings.frequency_ms = GAME_BUTTON_POLL_MS;
            game_settings.reaction_ms = default_reaction_ms;
            game_settings.game_duriation_sec = default_duration_sec;
            game_settings.difficulty_level1 = 500U - ((500U - 30U) * level_step) / 9U;
            game_settings.difficulty_level2 = 3U - (level>5 ? 2U : (level>2 ? 1U : 0U)); // ширина волны: 3,2,1
            break;

        case GAME_STATE_PILOT_NAVIGATOR:
            // Пилот: 5000 мс (уровень 1) -> 1000 мс (уровень 10).
            // Штурман: в 5 раз чаще (1000 мс -> 200 мс).
            game_settings.rounds = default_rounds;
            game_settings.frequency_ms = GAME_BUTTON_POLL_MS;
            game_settings.reaction_ms = default_reaction_ms;
            game_settings.game_duriation_sec = default_duration_sec;
            game_settings.difficulty_level1 = 5000U - ((5000U - 1000U) * level_step) / 9U;
            game_settings.difficulty_level2 = game_settings.difficulty_level1 / 5U;
            break;

        case GAME_STATE_RHYTHM:
            // Удар и пауза равны: время на ответ начинается с default_reaction_ms.
            // После каждого четвёртого удара темп ускоряется до 250 мс на ответ.
            game_settings.rounds = default_rounds;
            game_settings.frequency_ms = GAME_BUTTON_POLL_MS;
            game_settings.reaction_ms = default_reaction_ms;
            game_settings.game_duriation_sec = default_duration_sec;
            game_settings.difficulty_level1 = 2U * default_reaction_ms;
            game_settings.difficulty_level2 = 2U * GAME_REACTION_FAST_MS;
            break;

        default:
            game_settings.rounds = default_rounds;
            game_settings.frequency_ms = GAME_BUTTON_POLL_MS;
            game_settings.reaction_ms = default_reaction_ms;
            game_settings.game_duriation_sec = default_duration_sec;
            game_settings.difficulty_level1 = dd;
            game_settings.difficulty_level2 = dd;
            break;
    }
    ESP_LOGI("UI_ACTIONS",
             "Game %d level %d: rounds=%u, poll=%lu ms, response=%lu ms, duration=%lu s, diff1=%lu, diff2=%lu",
             gid, level,
             game_settings.rounds,
             (unsigned long)game_settings.frequency_ms,
             (unsigned long)game_settings.reaction_ms,
             (unsigned long)game_settings.game_duriation_sec,
             (unsigned long)game_settings.difficulty_level1,
             (unsigned long)game_settings.difficulty_level2);
}

// Уровни и звёзды из текущего screens.h (EEZ-проект v12).
// Эти объекты создаются вместе со всеми экранами в ui_init().
static void ui_levels_refresh(int gid) {
    int gi = score_game_index(gid);
    if (gi < 0 || gid != game_id || objects.levels == NULL) {
        return;
    }
    score_data_t snapshot;
    score_get_snapshot(&snapshot);
    uint8_t unlocked = snapshot.unlocked[gi];
    lv_obj_t *levels[9] = {
        objects.lvl_btn_1, objects.lvl_btn_2, objects.lvl_btn_3,
        objects.lvl_btn_4, objects.lvl_btn_5, objects.lvl_btn_6,
        objects.lvl_btn_7, objects.lvl_btn_8, objects.lvl_btn_9
    };
    lv_obj_t *locks[9] = {
        NULL, objects.llock2, objects.llock3, objects.llock4, objects.llock5,
        objects.llock6, objects.llock7, objects.llock8, objects.llock9
    };
    lv_obj_t *stars[9][3] = {
        {objects.sl1_0, objects.sl1_1, objects.sl1_2},
        {objects.sl2_0, objects.sl2_1, objects.sl2_2},
        {objects.sl3_0, objects.sl3_1, objects.sl3_2},
        {objects.sl4_0, objects.sl4_1, objects.sl4_2},
        {objects.sl5_0, objects.sl5_1, objects.sl5_2},
        {objects.sl6_0, objects.sl6_1, objects.sl6_2},
        {objects.sl7_0, objects.sl7_1, objects.sl7_2},
        {objects.sl8_0, objects.sl8_1, objects.sl8_2},
        {objects.sl9_0, objects.sl9_1, objects.sl9_2}
    };
    for (int i = 0; i < 9; i++) {
        bool open = i + 1 <= unlocked;
        if (levels[i] != NULL) {
            lv_obj_set_style_border_color(levels[i], lv_color_hex(open ? 0xFFFFFF : 0x3A3A45), 0);
            lv_obj_set_style_shadow_color(levels[i], lv_color_hex(0xFFFFFF), 0);
            lv_obj_set_style_shadow_width(levels[i], open ? 18 : 0, 0);
            lv_obj_set_style_shadow_opa(levels[i], open ? 90 : 0, 0);
        }
        if (locks[i] != NULL) {
            lv_obj_set_hidden(locks[i], open);
        }
        for (int star = 0; star < 3; star++) {
            if (stars[i][star] != NULL) {
                lv_image_set_src(stars[i][star],
                    (open && star < snapshot.stars[gi][i]) ? &img_star_on_20 : &img_star_off_20);
            }
        }
    }
    bool secret_open = unlocked >= 10;
    lv_obj_t *secret[2] = {objects.secret_btn, objects.sskull};
    for (int i = 0; i < 2; i++) {
        if (secret[i] != NULL) {
            lv_obj_set_hidden(secret[i], !secret_open);
        }
    }
    ui_refresh_points_all();
}

// Выбор уровня на экране Levels (userData кнопки = 1..10, 10 = секретный)
void action_level_select(lv_event_t * e){
    int lv = (int)(intptr_t)lv_event_get_user_data(e);
    if (lv < 1 || lv > 10) {
        return;
    }
    int gi = score_game_index(game_id);
    score_data_t snapshot;
    score_get_snapshot(&snapshot);
    if (gi < 0 || lv > snapshot.unlocked[gi]) {
        ESP_LOGI("UI_ACTIONS", "level %d locked", lv);
        return;
    }
    s_level = lv;
    apply_settings_from_level(game_id, s_level);
    // НЕ стартуем игру здесь — только показываем легенду и ждем кнопку Старт.
    // (раньше тут сразу ставился current_game = game_id, поэтому игра
    //  начиналась сама при входе с меню).
    game_request_stop();
    ui_mb_set_countdown(0);
    score_result_clear();
    game_request_idle_leds(0);
    lv_scr_load(objects.game);
    ui_mb_invalidate_mirror();
    ui_show_legend(objects.game, game_id, s_level, &game_settings);
    // Режим ожидания — Старт активен, Стоп заблокирован
    ui_update_game_buttons(false);
    ui_refresh_points_all();
    ensure_game_ui_timer();
}

// Кнопка "Ещё раз" на экране Result
void action_retry_level(lv_event_t * e) {
    (void)e;
    apply_settings_from_level(game_id, s_level);
    score_result_clear();
    s_ui_session = game_request_start((game_state_t)game_id, s_level, &game_settings);
    if (s_ui_session == 0) {
        ESP_LOGW("UI_ACTIONS", "start ignored: game busy or invalid");
        return;
    }
    lv_scr_load(objects.game);
    ui_mb_invalidate_mirror();
    ui_show_legend(objects.game, game_id, s_level, &game_settings);
    ui_update_game_buttons(true);
    ui_refresh_points_all();
    ensure_game_ui_timer();
}

// Кнопка "Следующий раунд" на экране Result
void action_continue_to_levels(lv_event_t * e) {
    (void)e;
    game_request_stop();
    score_result_clear();
    ui_update_game_buttons(false);
    ui_levels_refresh(game_id); // Звёзды и замки до показа экрана.
    lv_scr_load(objects.levels);
    levels_after_refresh(game_id);
    ui_refresh_points_all();
    ensure_game_ui_timer();
}

// Функция для кнопки "Старт" (вызывается из интерфейса)
void action_start_selected_game(lv_event_t * e) {
    (void)e;
    // Пока идет игра — повторный Старт запрещен (кнопка и так disabled, это страховка)
    if (game_is_running()) {
        ESP_LOGI("UI_ACTIONS", "start ignored, game already running");
        ui_update_game_buttons(true);
        return;
    }
    apply_settings_from_level(game_id, s_level);
    score_result_clear();
    s_ui_session = game_request_start((game_state_t)game_id, s_level, &game_settings);
    if (s_ui_session == 0) {
        ESP_LOGW("UI_ACTIONS", "start ignored: game busy or invalid");
        return;
    }
    ui_show_legend(objects.game, game_id, s_level, &game_settings);
    ui_update_game_buttons(true);
    ensure_game_ui_timer();
}

// Функция для кнопки "Стоп / Пауза" (вызывается из интерфейса)
void action_stop_current_game(lv_event_t * e) {
    (void)e;
    if (!game_is_running()) {
        // Игра не запущена — Стоп нечего останавливать
        ui_update_game_buttons(false);
        return;
    }
    //Возвращаем в меню ожидания (ручная остановка — экран Result НЕ показываем)
    game_request_stop();
    ui_mb_set_countdown(0);
    score_result_clear();
    game_request_idle_leds(0);
    ui_update_game_buttons(false);
}

// Обновление общего счета:
// 1) var points_text (если лейблы привязаны в EEZ — подхватит тик);
// 2) прямые записи в именованные лейблы (ГЛАВНЫЙ путь, от привязок не зависит).
// Поиск по подстроке "очков" удален навсегда: он затирал легенду и не находил пустые лейблы.
void ui_refresh_points_all(void) {
    uint32_t total = score_total_points();
    char pbuf[32];
    snprintf(pbuf, sizeof(pbuf), "%lu очков", (unsigned long)total);
    set_var_points_text(pbuf);
    if (objects.pts_main != NULL) {
        lv_label_set_text(objects.pts_main, pbuf);
    }
    if (objects.pts_levels != NULL) {
        lv_label_set_text(objects.pts_levels, pbuf);
    }
    if (objects.pts_game != NULL) {
        lv_label_set_text(objects.pts_game, pbuf);
    }
    if (objects.pts_result != NULL) {
        lv_label_set_text(objects.pts_result, pbuf);
    }

    const status_def_t *st = score_current_status(total);
    if (st != NULL) {
        char sbuf[96];
        if (st->emoji != NULL && st->emoji[0] != '\0') {
            snprintf(sbuf, sizeof(sbuf), "%s %s", st->emoji, st->name);
        } else {
            snprintf(sbuf, sizeof(sbuf), "%s", st->name);
        }
        set_var_status_text(sbuf);
        if (objects.status_word != NULL) {
            lv_label_set_text(objects.status_word, sbuf);
        }
    }
}

// --- Блокировка кнопок Старт/Стоп + переход на экран Result ---
// running=true (игра идет): Старт disabled, Стоп enabled.
// running=false (ожидание): Старт enabled, Стоп disabled.
static void ui_update_game_buttons(bool running) {
    if (objects.start_game_btn != NULL) {
        if (running) {
            lv_obj_add_state(objects.start_game_btn, LV_STATE_DISABLED);
        } else {
            lv_obj_clear_state(objects.start_game_btn, LV_STATE_DISABLED);
        }
    }
    if (objects.stop_game_btn != NULL) {
        if (running) {
            lv_obj_clear_state(objects.stop_game_btn, LV_STATE_DISABLED);
        } else {
            lv_obj_add_state(objects.stop_game_btn, LV_STATE_DISABLED);
        }
    }
}

static void ensure_game_ui_timer(void) {
    if (s_game_ui_timer == NULL) {
        // Опрос каждые 200 мс на ядре LVGL: безопасно читать current_game и забирать результат.
        s_game_ui_timer = lv_timer_create(game_ui_timer_cb, 200, NULL);
    }
}

// Заполнить экран Result и показать его. Вызывается только из UI-таймера (ядро 0).
static void ui_show_game_result(const score_last_result_t *r) {
    if (r == NULL) {
        return;
    }
    char note[96];
    char score[96];
    switch (r->kind) {
        case SCORE_RES_AVGMS:
            // Вспышка: всегда показываем среднее время реакции по попаданиям (пропуски не учитываем)
            if (r->total > 0) {
                if (r->got > 0) {
                    snprintf(note, sizeof(note), "Уровень %d: %lu/%lu, среднее %lu мс",
                             r->level, (unsigned long)r->got, (unsigned long)r->total,
                             (unsigned long)r->avg_ms);
                } else {
                    snprintf(note, sizeof(note), "Уровень %d: 0/%lu, нет попаданий",
                             r->level, (unsigned long)r->total);
                }
            } else {
                snprintf(note, sizeof(note), "Уровень %d: среднее %lu мс",
                         r->level, (unsigned long)r->avg_ms);
            }
            break;
        case SCORE_RES_WIN:
            snprintf(note, sizeof(note), "Уровень %d: %s", r->level, r->win ? "победа!" : "не собрано");
            break;
        case SCORE_RES_HITS:
        default:
            snprintf(note, sizeof(note), "Уровень %d: %lu/%lu", r->level, (unsigned long)r->got, (unsigned long)r->total);
            break;
    }
    snprintf(score, sizeof(score), "+%d очков, звезды %d/3", r->points_earned, r->stars);
    // Кладем в vars — tick_screen_result сам разложит их по лейблам
    // (именно get_var_result_* линкер и не находил).
    set_var_result_note(note);
    set_var_result_score(score);
    // Лейблы из твоего описания: metrics_ms <- result_note, metrics_points <- result_score.
    // Дублируем напрямую в объекты для мгновенного обновления (до следующего тика EEZ).
    if (objects.metrics_ms != NULL) {
        lv_label_set_text(objects.metrics_ms, note);
    }
    if (objects.metrics_points != NULL) {
        lv_label_set_text(objects.metrics_points, score);
    }
    // Звезды: активные — яркие, неактивные — приглушенные.
    // (Через opa, чтобы не зависеть от имен картинок в images.h.
    //  Если хочешь смену src — замени на lv_image_set_src со своими img_star_on/off.)
    lv_obj_t *stars[3] = { objects.result_star_1, objects.result_star_2, objects.result_star_3 };
    for (int i = 0; i < 3; i++) {
        if (stars[i] == NULL) {
            continue;
        }
        lv_opa_t opa = (i < r->stars) ? LV_OPA_COVER : LV_OPA_20;
        lv_obj_set_style_opa(stars[i], opa, 0);
        // Для image-объектов яркость тоже через image_opa (на всякий случай ставим оба):
        lv_obj_set_style_image_opa(stars[i], opa, 0);
    }
    ui_update_game_buttons(false);
    if (objects.result != NULL) {
        lv_scr_load(objects.result);
    }
    ui_refresh_points_all();
    ESP_LOGI("UI_ACTIONS", "game over: gid=%d lv=%d stars=%d pts=%d", r->game_id, r->level, r->stars, r->points_earned);
}

static void game_ui_timer_cb(lv_timer_t *t) {
    (void)t;
    // 1. Держать кнопки в правильном состоянии (дешево, можно каждый тик)
    bool running = game_is_running();
    ui_update_game_buttons(running);
    // 2. Подтягивать общий счет на случай смены окна мимо наших экшенов
    // (навигация средствами EEZ): раз в секунду, дешево.
    static uint8_t s_pts_div = 0;
    if (++s_pts_div >= 5) {
        s_pts_div = 0;
        ui_refresh_points_all();
    }
    // 2. Если движок (ядро 1) закончил игру и положил результат — показать окно Result.
    // Ручной Стоп гасит флаг через score_result_clear(), поэтому Result всплывет
    // только при естественном конце игры, а не при Стопе.
    if (!running && score_result_ready()) {
        score_last_result_t r;
        if (score_result_take(&r) && r.session_id == s_ui_session) {
            ui_show_game_result(&r);
        }
    }
}
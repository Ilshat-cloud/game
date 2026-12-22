#include "legends.h"
#include "vars.h"
#include <string.h>
#include <stdio.h>

// Статика: тексты лежат во flash, грузить нечего, только читать.
static const game_legend_t GAME_LEGENDS[] = {
    // [0] GAME_STATE_MENU, нет легенды
    { "", "", "", "" },
    // [1] GAME_STATE_RESERVED, нет легенды
    { "", "", "", "" },
    // [2] Гашение соседей
    {
        "Соседи",
        "Гаси пару вовремя",
        "Цель: погасить все пары и набрать максимум очков.",
        "Как играть:\n"
        "Горят все 10. Каждый раунд гаснут ДВА светодиода:\n"
        "один слева, один справа.\n"
        "Жми ОБЕ погасшие кнопки ОДНОВРЕМЕННО.\n"
        "На пару даётся 2 секунды. Не успел или нажал не те, раунд сгорает, идёт следующий.\n"
    },
    // [3] Вспышка
    {
        "Вспышка",
        "Жми на вспышку",
        "Цель: минимальное суммарное время за все мишени.",
        "Как играть:\n"
        "Загорается ОДНА случайная кнопка, жми её мгновенно.\n"
        "Сразу вспыхивает следующая. Замеряется общее время.\n"
        "Чем меньше миллисекунд, тем больше звёзд."
    },
    // [4] Память (Simon)
    {
        "Память",
        "Повтори sequence",
        "Цель: дойти как можно дальше по цепочке.",
        "Как играть:\n"
        "Смотри вспышки и повторяй цепочку кнопок 1 в 1.\n"
        "Каждый уровень цепочка длиннее на один шаг.\n"
        "Длинные цепочки показывают только последние 10 шагов.\n"
        "10 секунд без нажатия или ошибка, конец игры."
    },
    // [5] Бей крота
    {
        "Бей крота",
        "Успей поймать",
        "Цель: набить как можно больше кротов за время раунда.",
        "Как играть:\n"
        "Крот, один горящий светодиод. Бей по нему крот тут же прыгает на новое место.\n"
        "Время вышло, считаем кротов."
    },
    // [6] Свечи
    {
        "Свечи",
        "Спаси свечу",
        "Цель: дожить до конца времени, сохранив как можно больше свечей.",
        "Как играть:\n"
        "Все 10 свечей горят. Случайная начинает гаснуть\n"
        "и тускнеет на глазах.\n"
        "Успей нажать гаснущую, она спасена и горит дальше.\n"
        "Погасла полностью, минус жизнь. Сгорели все - проигрыш\n"
    },
    // [7] Тайный код
    {
        "Тайный код",
        "Взломай код",
        "Цель: взломать как можно больше кодов за общее время.",
        "Как играть:\n"
        "Компьютер загадал код из неповторяющихся кнопок.\n"
        "Вводи комбинацию, 2 секунды видишь подсказку:\n"
        "горит ровно, кнопка на своём месте,\n"
        "мигает, кнопка не на своём месте.\n"
    },
    // [8] Зеркало
    {
        "Зеркало",
        "Жми зеркально",
        "Цель: правильно ответить на все раунды.",
        "Как играть:\n"
        "Точка загорается слева или справа.\n"
        "Жми ЗЕРКАЛЬНУЮ точку: тот же номер на другой половине\n"
        "Не успел за таймер, раунд сгорает."
    },
    // [9] Светофор
    {
        "Светофор",
        "Только на зелёный",
        "Цель: пройти цепочки с минимумом штрафов.",
        "Как играть:\n"
        "Идут цепочки из 3-8 целей, жми каждую вовремя.\n"
        "Внезапно ВСЁ МИГАЕТ 1.5 секунды, это КРАСНЫЙ свет.\n"
        "Не трогай кнопки! Нажатие, двойной штраф.\n"
        "В конце считаются попадания и штрафы."
    },
    // [10] Эл. цепь
    {
        "Эл. цепь",
        "Собери паттерн",
        "Цель: восстановить показанный узор раньше таймера.",
        "Как играть:\n"
        "Запомни узор за 3 секунды, панель погаснет.\n"
        "Каждая кнопка меняет схему по-своему:\n"
        "1-я крутит сама себя; 2-я меняет местами 1 и 5;\n"
        "3-я сдвигает левую пятёрку; 4-я меняет 3 и 5;\n"
        "5-я дёргает случайную пару; 6-10 щёлкают себя с соседями.\n"
        "• Совпал с целью, цепь собрана."
    },
    // [11] Волна
    {
        "Волна",
        "Поймай волну",
        "Цель: откатать все заезды с минимумом промахов.",
        "Как играть:\n"
        "Волна бежит. Жми ТОЛЬКО горящие кнопки.\n"
        "Нажал мимо волны, промах.\n"
        "Каждый новый заезд волна быстрее. Выдержи все."
    },
    // [12] Пилот
    {
        "Пилот",
        "Две руки сразу",
        "Цель: продержать баланс все этапы и набить цели штурмана.",
        "Как играть:\n"
        "ЛЕВАЯ половина: ДЕРЖИ баланс, две светящиеся точки. Жми на них, пока они горят, чтобы удерживать баланс.\n"
        "ПРАВАЯ половина: БЕЙ вспыхивающие цели, они меняются часто.\n"
        "Пилот дотерпел все этапы, победа. Сорвал баланс, штраф."
    },
    // [13] Ритм
    {
        "Ритм",
        "Держи такт",
        "Цель: попасть в максимум ударов и не шуметь между ними.",
        "Как играть:\n"
        "Вспыхивает случайная кнопка, это удар метронома."
        "Жми ЕЁ, пока она горит."
        "Половина времени между ударами, тишина."
        "Нажал в тишине или не ту кнопку, фальстарт.\n"
        "Каждые 4 удара темп быстрее. Выдержи все."
    },
};

// Прототипы локальных функций (реализация ниже)
static lv_obj_t *legend_find_label(lv_obj_t *root, const char *want);
static void legend_timer_cb(lv_timer_t *t);

// Текст прошлой показанной легенды (по нему находим лейбл без имён из EEZ)
static char s_last_shown[768] = "Legend_of_game";
// Отложенный показ: экран + готовый текст
static lv_obj_t *s_pending_scr = NULL;
static char s_pending_text[768];
static lv_timer_t *s_pending_timer = NULL;

const game_legend_t *legend_for_game(int game_state_id) {
    if ((game_state_id < 2) || (game_state_id > 13)) {
        return NULL;
    }
    return &GAME_LEGENDS[game_state_id];
}

void legend_describe(int game_id, int level, const game_settings_t *gs, char *buf, size_t len) {
    const game_legend_t *lg = legend_for_game(game_id);
    if ((lg == NULL) || (buf == NULL) || (len == 0)) {
        return;
    }
    if ((level < 1) || (level > 10)) {
        level = 1;
    }
    char line[160];
    if (gs == NULL) {
        line[0] = '\0';
    } else if (game_id == GAME_STATE_NEIGHBOR_QUENCH) {
        snprintf(line, sizeof(line), "Уровень %d: раундов %u, на пару, 2 с.",
                 level, (unsigned)gs->rounds);
    } else if (game_id == GAME_STATE_FLASH) {
        snprintf(line, sizeof(line), "Уровень %d: мишеней %u, зевок 5 с, конец.",
                 level, (unsigned)gs->rounds);
    } else if (game_id == GAME_STATE_SIMON) {
        snprintf(line, sizeof(line), "Уровень %d: цепочка до %u, на ввод, 10 с.",
                 level, (unsigned)gs->rounds);
    } else if (game_id == GAME_STATE_WHACK_MOLE) {
        snprintf(line, sizeof(line), "Уровень %d: время %lu с, бей быстрее!",
                 level, (unsigned long)gs->game_duriation_sec);
    } else if (game_id == GAME_STATE_CANDLE_SHOOT) {
        double secs = (double)gs->difficulty_level1 / 1000.0;
        snprintf(line, sizeof(line), "Уровень %d: время %lu с, свеча гаснет за %.1f с.",
                 level, (unsigned long)gs->game_duriation_sec, secs);
    } else if (game_id == GAME_STATE_SECRET_CODE) {
        snprintf(line, sizeof(line), "Уровень %d: код из %lu, время %lu с.",
                 level, (unsigned long)gs->difficulty_level1,
                 (unsigned long)gs->game_duriation_sec);
    } else if (game_id == GAME_STATE_MIRROR) {
        snprintf(line, sizeof(line), "Уровень %d: раундов %u, ответ за %lu с.",
                 level, (unsigned)gs->rounds, (unsigned long)gs->difficulty_level1);
    } else if (game_id == GAME_STATE_TRAFFIC_LIGHT) {
        double secs = (double)gs->difficulty_level1 / 1000.0;
        snprintf(line, sizeof(line), "Уровень %d: цепочек %u, реакция %.1f с.",
                 level, (unsigned)gs->rounds, secs);
    } else if (game_id == GAME_STATE_ELECTRIC_CIRCUIT) {
        snprintf(line, sizeof(line), "Уровень %d: точек в узоре %lu, время %lu с.",
                 level, (unsigned long)gs->difficulty_level1,
                 (unsigned long)gs->game_duriation_sec);
    } else if (game_id == GAME_STATE_WAVE_CHASE) {
        snprintf(line, sizeof(line), "Уровень %d: заездов %u, ширина волны %lu.",
                 level, (unsigned)gs->rounds, (unsigned long)gs->difficulty_level2);
    } else if (game_id == GAME_STATE_PILOT_NAVIGATOR) {
        snprintf(line, sizeof(line), "Уровень %d: этапов %u, пилот %lu мс / штурман %lu мс.",
                 level, (unsigned)gs->rounds,
                 (unsigned long)gs->difficulty_level1,
                 (unsigned long)gs->difficulty_level2);
    } else if ((game_id == 13) || (game_id == (int)GAME_STATE_RHYTHM)) {
        snprintf(line, sizeof(line), "Уровень %d: ударов %u, темп %lu-%lu мс.",
                 level, (unsigned)gs->rounds,
                 (unsigned long)gs->difficulty_level1,
                 (unsigned long)gs->difficulty_level2);
    } else {
        line[0] = '\0';
    }
    if (level == 10) {
        snprintf(buf, len, "%s. СЕКРЕТНЫЙ УРОВЕНЬ: предельная сложность!\n%s\n%s\n%s",
                 lg->name, lg->goal, lg->how, line);
    } else {
        snprintf(buf, len, "%s. %s\n%s\n%s",
                 lg->name, lg->goal, lg->how, line);
    }
}

// Ищем лейбл легенды без имён из EEZ: тот, чей текст совпадает с заданным.
static lv_obj_t *legend_find_label(lv_obj_t *root, const char *want) {
    if ((root == NULL) || (want == NULL)) {
        return NULL;
    }
    if (lv_obj_check_type(root, &lv_label_class)) {
        const char *t = lv_label_get_text(root);
        if ((t != NULL) && (strcmp(t, want) == 0)) {
            return root;
        }
        return NULL;
    }
    uint32_t cc = lv_obj_get_child_count(root);
    for (uint32_t i = 0; i < cc; i++) {
        lv_obj_t *found = legend_find_label(lv_obj_get_child(root, i), want);
        if (found != NULL) {
            return found;
        }
    }
    return NULL;
}

static void legend_timer_cb(lv_timer_t *t) {
    (void)t;
    s_pending_timer = NULL;
    if (s_pending_scr == NULL || !lv_obj_is_valid(s_pending_scr)) {
        s_pending_scr = NULL;
        return;
    }
    lv_obj_t *lab = legend_find_label(s_pending_scr, s_last_shown);
    if (lab == NULL) {
        lab = legend_find_label(s_pending_scr, "Legend_of_game");
    }
    if (lab != NULL) {
        lv_label_set_text(lab, s_pending_text);
        strncpy(s_last_shown, s_pending_text, sizeof(s_last_shown) - 1);
        s_last_shown[sizeof(s_last_shown) - 1] = '\0';
    }
    s_pending_scr = NULL;
}

void ui_show_legend(lv_obj_t *scr, int game_id, int level, const game_settings_t *settings) {
    legend_describe(game_id, level, settings, s_pending_text, sizeof(s_pending_text));
    // Главный путь — EEZ-переменная; поиск лейбла остаётся резервным.
    set_var_legend_of_game(s_pending_text);
    s_pending_scr = scr;
    if (s_pending_timer != NULL) {
        lv_timer_delete(s_pending_timer);
        s_pending_timer = NULL;
    }
    s_pending_timer = lv_timer_create(legend_timer_cb, 300, NULL);
    if (s_pending_timer != NULL) {
        lv_timer_set_repeat_count(s_pending_timer, 1);
    }
}

#include "legends.h"
#include "vars.h"
#include "screens.h"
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
        "На пару ограниченное время: от 1000 до 280 мс по уровню.\n"
        "Не успел или нажал не те, раунд сгорает.\n"
    },
    // [3] Вспышка
    {
        "Вспышка",
        "Жми на вспышку",
        "Цель: минимальное суммарное время за все мишени.",
        "Как играть:\n"
        "Загорается ОДНА случайная кнопка, жми её мгновенно.\n"
        "На ответ 1000-280 мс по уровню. У тебя 3 жизни.\n"
        "Средняя реакция 280-1000 мс влияет на очки и звёзды."
    },
    // [4] Память (Simon)
    {
        "Память",
        "Повтори sequence",
        "Цель: дойти как можно дальше по цепочке.",
        "Как играть:\n"
        "Смотри вспышки и повторяй цепочку кнопок 1 в 1.\n"
        "Между цепочками горит всё табло; после показа всё\n"
        "табло моргает 1 раз - можно вводить. При ошибке\n"
        "табло мигает 3 раза.\n"
        "Длинные цепочки показывают только последние 10 шагов."
    },
    // [5] Бей крота
    {
        "Бей крота",
        "Успей поймать",
        "Цель: набить как можно больше кротов за время раунда.",
        "Как играть:\n"
        "Крот - горящий светодиод. Успей нажать на него.\n"
        "Попал или время вышло - появится новый крот.\n"
        "В конце считаются попадания и пропуски."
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
        "Жми и держи кнопку, пока проверяешь место:\n"
        "горит ровно - на своём месте, мигает - есть в коде,\n"
        "не горит - лишняя. Отпустил - гаснет.\n"
        "Держишь >= 1 с - подсказка и сброс ввода.\n"
        "Короткое нажатие (< 1 с) - ввод в последовательность."
    },
    // [8] Зеркало
    {
        "Зеркало",
        "Жми зеркально",
        "Цель: правильно ответить на все раунды.",
        "Как играть:\n"
        "Точка загорается слева или справа.\n"
        "Жми ЗЕРКАЛЬНУЮ пару, например если загорелся левый верхний угол, жми правый верхний.\n"
        "Не успел за таймер, раунд сгорает."
    },
    // [9] Светофор
    {
        "Светофор",
        "Только на зелёный",
        "Цель: пройти цепочки с минимумом штрафов.",
        "Как играть:\n"
        "Идут цепочки из 3-8 целей, жми каждую вовремя.\n"
        "Внезапно загораются ВСЕ 10 кнопок на 1.5 с - это КРАСНЫЙ свет.\n"
        "Новое нажатие на красном - мгновенный проигрыш!\n"
        "В конце считаются попадания и штрафы."
    },
    // [10] Эл. цепь
    {
        "Эл. цепь",
        "Собери паттерн",
        "Цель: восстановить показанный узор раньше таймера.",
        "Как играть:\n"
        "Запомни узор за 5 секунд, панель погаснет.\n"
        "Каждая кнопка меняет схему по-своему:\n"
        "1-я крутит сама себя; 2-я меняет местами 1 и 5;\n"
        "3-я сдвигает левую пятёрку; 4-я меняет 3 и 5;\n"
        "5-я дёргает случайную пару; 6-10 щёлкают себя с соседями.\n"
        "Совпал с целью, цепь собрана."
    },
    // [11] Волна
    {
        "Волна",
        "Поймай волну",
        "Цель: откатать все заезды с минимумом промахов.",
        "Как играть:\n"
        "Волна бежит. Жми ТОЛЬКО горящие кнопки.\n"
        "Попал по волне - она сразу разворачивается назад и идёт следующий раунд.\n"
        "Нажал мимо волны или пропустил волну - промах.\n"
        "Каждый новый раунд волна быстрее (до 30 мс). Выдержи все."
    },
    // [12] Пилот
    {
        "Пилот",
        "Две руки сразу",
        "Цель: продержать баланс все этапы и набить цели штурмана.",
        "Как играть:\n"
        "Левая половина - пилот: удерживай одну горящую кнопку.\n"
        "Правая половина - штурман: загораются две кнопки,\n"
        "прожми их по одной (или вместе), пока не сменился узор.\n"
        "Штурман меняется в 5 раз чаще пилота."
    },
    // [13] Ритм
    {
        "Ритм",
        "Держи такт",
        "Цель: попасть в максимум ударов и не шуметь между ними.",
        "Как играть:\n"
        "Вспыхивает случайная кнопка, это удар метронома.\n"
        "Жми ЕЁ, пока длится окно удара.\n"
        "Между ударами - тишина. Нажатие - фальстарт.\n"
        "Каждые 4 удара темп быстрее, окно не меньше 280 мс."
    },
};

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
        snprintf(line, sizeof(line), "Уровень %d: раундов %u, ответ %lu мс.",
                 level, (unsigned)gs->rounds, (unsigned long)gs->reaction_ms);
    } else if (game_id == GAME_STATE_FLASH) {
        snprintf(line, sizeof(line), "Уровень %d: мишеней %u, ответ %lu мс.",
                 level, (unsigned)gs->rounds, (unsigned long)gs->reaction_ms);
    } else if (game_id == GAME_STATE_SIMON) {
        snprintf(line, sizeof(line), "Уровень %d: цепочка до %u, на ввод, 10 с.",
                 level, (unsigned)gs->rounds);
    } else if (game_id == GAME_STATE_WHACK_MOLE) {
        snprintf(line, sizeof(line), "Уровень %d: время %lu с, на крота %lu мс.",
                 level, (unsigned long)gs->game_duriation_sec, (unsigned long)gs->reaction_ms);
    } else if (game_id == GAME_STATE_CANDLE_SHOOT) {
        snprintf(line, sizeof(line), "Уровень %d: время %lu с, свеча гаснет за %lu мс.",
                 level, (unsigned long)gs->game_duriation_sec, (unsigned long)gs->difficulty_level1);
    } else if (game_id == GAME_STATE_SECRET_CODE) {
        snprintf(line, sizeof(line), "Уровень %d: код из %lu, время %lu с.",
                 level, (unsigned long)gs->difficulty_level1,
                 (unsigned long)gs->game_duriation_sec);
    } else if (game_id == GAME_STATE_MIRROR) {
        snprintf(line, sizeof(line), "Уровень %d: раундов %u, ответ за %lu мс.",
                 level, (unsigned)gs->rounds, (unsigned long)gs->difficulty_level1);
    } else if (game_id == GAME_STATE_TRAFFIC_LIGHT) {
        snprintf(line, sizeof(line), "Уровень %d: цепочек %u, реакция %lu мс.",
                 level, (unsigned)gs->rounds, (unsigned long)gs->difficulty_level1);
    } else if (game_id == GAME_STATE_ELECTRIC_CIRCUIT) {
        snprintf(line, sizeof(line), "Уровень %d: точек в узоре %lu, время %lu с.",
                 level, (unsigned long)gs->difficulty_level1,
                 (unsigned long)gs->game_duriation_sec);
    } else if (game_id == GAME_STATE_WAVE_CHASE) {
        snprintf(line, sizeof(line), "Уровень %d: заездов %u, волна %lu мс -> 30 мс, ширина %lu.",
                 level, (unsigned)gs->rounds, (unsigned long)gs->difficulty_level1,
                 (unsigned long)gs->difficulty_level2);
    } else if (game_id == GAME_STATE_PILOT_NAVIGATOR) {
        snprintf(line, sizeof(line), "Уровень %d: этапов %u, пилот %lu мс / штурман %lu мс.",
                 level, (unsigned)gs->rounds,
                 (unsigned long)gs->difficulty_level1,
                 (unsigned long)gs->difficulty_level2);
    } else if ((game_id == 13) || (game_id == (int)GAME_STATE_RHYTHM)) {
        snprintf(line, sizeof(line), "Уровень %d: ударов %u, окно %lu-%lu мс.",
                 level, (unsigned)gs->rounds,
                 (unsigned long)(gs->difficulty_level1 / 2),
                 (unsigned long)(gs->difficulty_level2 / 2));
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

void ui_show_legend(lv_obj_t *scr, int game_id, int level, const game_settings_t *settings) {
    char text[768];
    legend_describe(game_id, level, settings, text, sizeof(text));
    set_var_legend_of_game(text);
    // В текущем screens.c у лейбла легенды явный идентификатор legend_label.
    if (scr == objects.game && objects.legend_label != NULL && lv_obj_is_valid(objects.legend_label)) {
        lv_label_set_text(objects.legend_label, text);
    }
}

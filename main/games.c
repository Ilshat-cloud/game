#include "games.h"
#include "score_storage.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_random.h"
#include "esp_timer.h"
#include <led_strip.h>
#include "mcp23s17.h"
#include "ui_mailbox.h"
#include <stddef.h>

#define ONBOARD_LED_PIN 0  // Твой пин IO0

static const char *TAG = "games_engine";
// Общая заявка UI -> игровая задача. К SPI и физическим LED обращается
// только games_task; номер сессии отличает быстрый повтор той же игры.
static portMUX_TYPE s_game_lock = portMUX_INITIALIZER_UNLOCKED;
static game_state_t s_requested_game = GAME_STATE_MENU;
static game_settings_t s_requested_settings;
static int s_requested_level = 1;
static uint32_t s_requested_session = 0;
static uint16_t s_idle_leds = 0;
static uint32_t s_running_session = 0; // принадлежит только games_task


// Прототипы локальных функций (реализация ниже)
static led_strip_handle_t onboard_led_init(void);
static void run_neighbor_quench_game(uint8_t total_rounds, uint32_t frequency_ms);
static void run_flash_game(uint8_t rounds, uint32_t frequency_ms);
static void run_simon_game(uint8_t max_levels, uint32_t frequency_ms);
static void run_whack_mole_game(uint32_t duration_seconds, uint32_t frequency_ms);
static void run_candle_shoot_game(uint32_t burn_time_ms, uint32_t game_duration_sec);
static void run_secret_code_game(uint8_t code_length, uint8_t max_inputs_per_round, uint32_t game_duration_sec, uint32_t frequency_ms);
static void run_mirror_game(uint8_t rounds, uint32_t timeout_sec, uint32_t frequency_ms);
static void run_traffic_light_game(uint8_t rounds, uint32_t hit_timeout_sec, uint32_t frequency_ms);
static uint16_t apply_circuit_transformation(uint8_t btn_idx, uint16_t current_state);
static void run_electric_circuit_game(uint8_t target_count, uint32_t timeout_sec, uint32_t frequency_ms);
static void run_wave_chase_game(uint8_t rounds, uint32_t initial_speed_ticks, uint32_t speed_step_ticks,uint8_t width);
static uint16_t generate_two_random_dots(uint8_t offset);
static void run_pilot_navigator_game(uint8_t rounds, uint32_t pilot_interval_ms, uint32_t navigator_interval_ms, uint32_t frequency_ms);
static void run_rhythm_game(uint8_t beats, uint32_t start_interval_ms, uint32_t min_interval_ms, uint32_t frequency_ms);
static void UpdateLed(led_strip_handle_t led_strip);
static bool game_running_session(game_state_t expected);
static void game_complete_if_current(void);
static void game_wait_ms(uint32_t ms);
static void game_delay_until(TickType_t *last, TickType_t period);

uint32_t game_request_start(game_state_t game, int level, const game_settings_t *settings) {
    uint32_t session = 0;
    if (game < GAME_STATE_NEIGHBOR_QUENCH || game > GAME_STATE_RHYTHM ||
        level < 1 || level > 10 || settings == NULL || settings->frequency_ms == 0) {
        return 0;
    }
    portENTER_CRITICAL(&s_game_lock);
    if (s_requested_game == GAME_STATE_MENU) {
        s_requested_session++;
        if (s_requested_session == 0) {
            s_requested_session++;
        }
        s_requested_game = game;
        s_requested_level = level;
        s_requested_settings = *settings;
        s_idle_leds = 0;
        session = s_requested_session;
    }
    portEXIT_CRITICAL(&s_game_lock);
    return session;
}

void game_request_stop(void) {
    portENTER_CRITICAL(&s_game_lock);
    s_requested_game = GAME_STATE_MENU;
    s_requested_session++;
    s_idle_leds = 0;
    portEXIT_CRITICAL(&s_game_lock);
}

bool game_is_running(void) {
    bool running;
    portENTER_CRITICAL(&s_game_lock);
    running = s_requested_game != GAME_STATE_MENU;
    portEXIT_CRITICAL(&s_game_lock);
    return running;
}

bool game_session_is_current(uint32_t session_id) {
    bool current;
    portENTER_CRITICAL(&s_game_lock);
    current = session_id != 0 && s_requested_session == session_id &&
              s_requested_game != GAME_STATE_MENU;
    portEXIT_CRITICAL(&s_game_lock);
    return current;
}

void game_request_idle_leds(uint16_t mask) {
    portENTER_CRITICAL(&s_game_lock);
    if (s_requested_game == GAME_STATE_MENU) {
        s_idle_leds = mask & MCP_BTN_MASK_ALL;
    }
    portEXIT_CRITICAL(&s_game_lock);
}

static bool game_running_session(game_state_t expected) {
    bool current;
    portENTER_CRITICAL(&s_game_lock);
    current = s_requested_game == expected && s_requested_session == s_running_session;
    portEXIT_CRITICAL(&s_game_lock);
    return current;
}

static void game_complete_if_current(void) {
    portENTER_CRITICAL(&s_game_lock);
    if (s_requested_session == s_running_session) {
        s_requested_game = GAME_STATE_MENU;
        s_idle_leds = 0;
    }
    portEXIT_CRITICAL(&s_game_lock);
}

// Небольшие интервалы позволяют Стопу прерывать праздничные паузы.
static void game_wait_ms(uint32_t ms) {
    while (ms > 0 && game_session_is_current(s_running_session)) {
        uint32_t part = ms > 10 ? 10 : ms;
        TickType_t ticks = pdMS_TO_TICKS(part);
        if (ticks == 0) {
            ticks = 1;
        }
        vTaskDelay(ticks);
        ms -= part;
    }
}

static void game_delay_until(TickType_t *last, TickType_t period) {
    TickType_t now = xTaskGetTickCount();
    if (period == 0) {
        period = 1;
    }
    // Не выполняем десятки циклов без задержки после длительной операции.
    if ((TickType_t)(now - *last) > period) {
        *last = now;
    }
    vTaskDelayUntil(last, period);
}

static led_strip_handle_t onboard_led_init(void) {
    led_strip_config_t strip_config = {
        .strip_gpio_num = ONBOARD_LED_PIN,
        .max_leds = 1,
        .led_pixel_format = LED_PIXEL_FORMAT_GRB,
        .led_model = LED_MODEL_WS2812,
        .flags.invert_out = false,
    };
    led_strip_rmt_config_t rmt_config = {
        .clk_src = RMT_CLK_SRC_DEFAULT,
        .resolution_hz = 10 * 1000 * 1000,
        .flags.with_dma = false,
    };
    led_strip_handle_t led_strip;
    ESP_ERROR_CHECK(led_strip_new_rmt_device(&strip_config, &rmt_config, &led_strip));
    return led_strip;
}

// Опрос 10 кнопок через MCP23S17 (CS1): бит (n-1) = 1, пока кнопка n нажата.
// Зеркало на экранные круги — через ящик (lv_* только с ядра 0).
static uint16_t s_last_btns = 0xFFFF;

uint16_t read_arcade_buttons(void) {
    uint16_t b = mcp23s17_read_buttons();
    if (b != s_last_btns) {
        s_last_btns = b;
        ui_mb_mirror_btns(b);
    }
    return b;
}

// Вывод на 10 светодиодов через MCP23S17 (CS0): бит (n-1) = 1 — LED n горит.
// Зеркало на экранные круги — через ящик (lv_* только с ядра 0).
static uint16_t s_last_leds = 0xFFFF;
static uint16_t s_last_hw_leds = 0xFFFF;

void write_arcade_leds(uint16_t led_mask) {
    uint16_t m = (uint16_t)(led_mask & 0x03FFu);
    if (m != s_last_hw_leds && mcp23s17_write_leds(m) == ESP_OK) {
        s_last_hw_leds = m;
    }
    if (m != s_last_leds) {
        s_last_leds = m;
        ui_mb_mirror_leds(m);
    }
}


// Реализация Игры 2: «Гашение соседей»
// total_rounds - общее количество раундов
// frequency_ms - частота опроса в миллисекундах (например, 50)
static void run_neighbor_quench_game(uint8_t total_rounds, uint32_t frequency_ms) {
    ESP_LOGI(TAG, "Starting Game 2: Neighbor Quench (Total rounds: %u, Freq: %lums)", total_rounds, (unsigned long)frequency_ms);

    TickType_t last_wake_time = xTaskGetTickCount();
    const TickType_t frequency = pdMS_TO_TICKS(frequency_ms);


    round_state_t r_state = ROUND_IDLE;
    uint16_t target_mask = 0; // Маска погасших кнопок, которые нужно нажать
    uint32_t tick_counter = 0;
    
    // 2 секунды на реакцию, пересчитанные под текущую частоту тика
    uint32_t timeout_ticks = 2000 / frequency_ms;
    
    int score = 0;
    uint8_t current_round = 0; // Локальный счетчик сыгранных раундов

    while (game_running_session(GAME_STATE_NEIGHBOR_QUENCH)) {
        // 1. Опрашиваем кнопки
        uint16_t pressed_buttons = read_arcade_buttons();
        if (pressed_buttons > 0) {
            ESP_LOGI(TAG, "Buttons pressed mask: 0x%04X", pressed_buttons);
        }

        switch (r_state) {
            case ROUND_IDLE:
                // Включаем все 10 светодиодов (биты 0..9)
                write_arcade_leds(0x03FF); 
                
                // Проверяем, не отыграли ли все раунды
                if (current_round >= total_rounds) {
                    r_state = GAME_OVER;
                    break;
                }

                // Пауза перед новым раундом (~0,2 секунды = 4 тика при 50мс)
                if (++tick_counter > (200 / frequency_ms)) {
                    tick_counter = 0;
                    current_round++; // Инкрементируем текущий раунд!
                    
                    // Выбираем 2 случайных светодиода: один из левой зоны (0-4), один из правой (5-9)
                    int left_idx = esp_random() % 5;
                    int right_idx = 5 + (esp_random() % 5);
                    
                    target_mask = (1 << left_idx) | (1 << right_idx);
                    
                    // Гасим выбранные светодиоды (инвертируем биты в маске)
                    write_arcade_leds(0x03FF & ~target_mask);
                    
                    r_state = ROUND_ACTIVE;
                    tick_counter = 0;
                }
                break;

            case ROUND_ACTIVE:
                // Проверяем нажатия игрока
                if (pressed_buttons > 0) {
                    if (pressed_buttons == target_mask) {
                        score++;
                        ESP_LOGI(TAG, "Hit! Score: %d (Round %u/%u)", score, current_round, total_rounds);
                        write_arcade_leds(0x03FF); // Успех: подсвечиваем всё
                        r_state = ROUND_IDLE;
                        tick_counter = 0;
                    } else if ((pressed_buttons & ~target_mask) != 0) {
                        ESP_LOGI(TAG, "Wrong buttons pressed!");
                        r_state = ROUND_IDLE;
                        tick_counter = 0;
                    }
                }

                // Таймер истек — игрок не успел среагировать
                if (++tick_counter > timeout_ticks) {
                    ESP_LOGI(TAG, "Timeout in round %u! Missed target.", current_round);
                    r_state = ROUND_IDLE;
                    tick_counter = 0;
                }
                break;

            case GAME_OVER:
                ESP_LOGI(TAG, "Game Over! Final Score: %d / %u", score, total_rounds);
                score_session_hits((uint32_t)score, (uint32_t)total_rounds);
                write_arcade_leds(0x0000); // Гасим всё
                
                game_wait_ms(GAME_OVER_TIMEOUT_MS);
                
                last_wake_time = xTaskGetTickCount(); // Показываем результат
                game_complete_if_current();  
                break;
        }

        // Задержка до следующего тика игрового цикла
        game_delay_until(&last_wake_time, frequency);
    }
}


// Реализация Игры 3: «Вспышка»
// rounds - число мишеней, frequency_ms - период опроса в миллисекундах (например, 10 или 20 мс)
static void run_flash_game(uint8_t rounds, uint32_t frequency_ms) {
    ESP_LOGI(TAG, "Starting Game 3: Flash (Rounds: %u, Tick: %lums)", rounds, (unsigned long)frequency_ms);

    TickType_t last_wake_time = xTaskGetTickCount();
    const TickType_t frequency = pdMS_TO_TICKS(frequency_ms);

    flash_state_t f_state = FLASH_SPAWN;
    uint16_t current_target_mask = 0;
    uint8_t current_round = 0;
    
    uint32_t total_game_ms = 0;
    int64_t target_start_us = 0;
    uint32_t hits_done = 0;
    uint16_t prev_buttons = 0;

    while (game_running_session(GAME_STATE_FLASH)) {
        uint16_t pressed_buttons = read_arcade_buttons();
        uint16_t new_buttons = (uint16_t)(pressed_buttons & ~prev_buttons);
        prev_buttons = pressed_buttons;

        switch (f_state) {
            case FLASH_SPAWN:
                if (current_round >= rounds) {
                    f_state = FLASH_GAME_OVER;
                    break;
                }

                current_round++;

                // Выбираем 1 случайный светодиод из 10 (биты 0..9)
                int random_idx = esp_random() % 10;
                current_target_mask = (1 << random_idx);

                // Зажигаем только эту мишень, остальное выключено
                write_arcade_leds(current_target_mask);
                target_start_us = esp_timer_get_time();
                f_state = FLASH_WAIT_HIT;
                ESP_LOGI(TAG, "Target spawned on LED index: %d (Round %u/%u)", random_idx, current_round, rounds);
                break;

            case FLASH_WAIT_HIT: {
                uint32_t reaction_ms = (uint32_t)((esp_timer_get_time() - target_start_us) / 1000);
                if (reaction_ms <= 5000 && pressed_buttons == current_target_mask && new_buttons == current_target_mask) {
                    write_arcade_leds(0x0000);
                    total_game_ms += reaction_ms;
                    hits_done++;
                    ESP_LOGI(TAG, "Hit! Reaction time: %lu ms", (unsigned long)reaction_ms);
                    f_state = FLASH_SPAWN;
                } else if (reaction_ms >= 5000) {
                    ESP_LOGW(TAG, "Round timeout! Player didn't react within 5 seconds.");
                    f_state = FLASH_GAME_OVER;
                }
                break;
            }

            case FLASH_GAME_OVER: {
                // Скорость и полнота прохождения учитываются одинаково при
                // полном прохождении и при тайм-ауте.
                uint32_t avg_ms = hits_done ? total_game_ms / hits_done : 0;
                score_session_flash(hits_done, rounds, avg_ms);
                ESP_LOGI(TAG, "Flash: %lu/%u, average %lu ms",
                         (unsigned long)hits_done, rounds, (unsigned long)avg_ms);
                
                write_arcade_leds(0x0000);
                game_wait_ms(GAME_OVER_TIMEOUT_MS);
                last_wake_time = xTaskGetTickCount(); // Пауза перед возвратом в меню
                game_complete_if_current();
                break;
            }
        }

        game_delay_until(&last_wake_time, frequency);
    }
}



static void run_simon_game(uint8_t max_levels, uint32_t frequency_ms) {
    ESP_LOGI(TAG, "Starting Game 4: Simon Says (Max levels: %u)", max_levels);

    TickType_t last_wake_time = xTaskGetTickCount();
    const TickType_t frequency = pdMS_TO_TICKS(frequency_ms);

    simon_state_t s_state = SIMON_ADD_STEP;
    
    uint8_t sequence[20]; // Массив последовательности до 20 шагов
    uint8_t current_level = 0;
    uint8_t completed_levels = 0;
    uint8_t input_index = 0;

    int tick_counter = 0;
    int step_display_index = 0;
    
    // Таймаут 10 секунд на ввод игрока (переведенный в тики)
    const uint32_t input_timeout_ticks = 10000 / frequency_ms;
    uint32_t input_idle_ticks = 0;

    bool last_button_state_pressed = false;

    while (game_running_session(GAME_STATE_SIMON)) {
        uint16_t pressed_buttons = read_arcade_buttons();

        switch (s_state) {
            case SIMON_ADD_STEP:
                if (current_level >= max_levels) {
                    ESP_LOGI(TAG, "CONGRATULATIONS! ALL %u LEVELS COMPLETED!", max_levels);
                    s_state = SIMON_GAME_OVER;
                    break;
                }

                // Добавляем случайный светодиод (0..9) в цепочку
                sequence[current_level] = (uint8_t)(esp_random() % 10);
                current_level++;
                
                step_display_index = 0;
                tick_counter = 0;
                s_state = SIMON_PLAY_SEQUENCE;
                ESP_LOGI(TAG, "Level %u generated", current_level);
                break;

            case SIMON_PLAY_SEQUENCE:
                tick_counter++;
                
                // Скользящее окно: если уровень > 10, показываем только последние 10 шагов ("тушение" старых)
                int start_index = (current_level > 10) ? (current_level - 10) : 0;
                int effective_steps = current_level - start_index;

                if (tick_counter == 1) {
                    // Зажигаем текущий светодиод из окна воспроизведения
                    int led_to_light = sequence[start_index + step_display_index];
                    write_arcade_leds(1 << led_to_light);
                } 
                else if (tick_counter == (int)(1000 / frequency_ms)) {
                    // Гасим светодиоды между шагами
                    write_arcade_leds(0x0000);
                } 
                else if (tick_counter == (int)(1500 / frequency_ms)) {
                    tick_counter = 0;
                    step_display_index++;
                    
                    if (step_display_index >= effective_steps) {
                        // Показ завершен, переходим к вводу игрока
                        input_index = 0;
                        input_idle_ticks = 0;
                        s_state = SIMON_WAIT_INPUT;
                        ESP_LOGI(TAG, "Your turn! Enter sequence.");
                    }
                }
                break;

            case SIMON_WAIT_INPUT:
                input_idle_ticks++;

                // Таймаут 10 секунд бездействия
                if (input_idle_ticks >= input_timeout_ticks) {
                    ESP_LOGW(TAG, "Timeout! Player didn't press anything for 10 seconds.");
                    s_state = SIMON_GAME_OVER;
                    break;
                }

                // Проверяем нажатия по фронту (чтобы палец нужно было отпускать)
                if (pressed_buttons > 0 && !last_button_state_pressed) {
                    last_button_state_pressed = true;
                    input_idle_ticks = 0; // Сбрасываем таймер при каждом нажатии

                    // Определяем номер нажатой кнопки (ищем бит от 0 до 9)
                    int pressed_idx = -1;
                    for (int i = 0; i < 10; i++) {
                        if (pressed_buttons & (1 << i)) {
                            pressed_idx = i;
                            break;
                        }
                    }

                    // Для скользящего окна правильный индекс с учетом смещения
                    int window_start = (current_level > 10) ? (current_level - 10) : 0;
                    int expected_led = sequence[window_start + input_index];

                    if (pressed_idx == expected_led) {
                        // Верно! Подсвечиваем нажатый диод в подтверждение
                        write_arcade_leds(1 << pressed_idx);
                        input_index++;

                        // Если игрок ввел всю текущую последовательность
                        int effective_len = (current_level > 10) ? 10 : current_level;
                        if (input_index >= effective_len) {
                            completed_levels++;
                            game_wait_ms(300);
                            last_wake_time = xTaskGetTickCount(); // Пауза успеха
                            write_arcade_leds(0x0000);
                            s_state = SIMON_NEXT_LEVEL;
                        }
                    } else {
                        // Ошибка в последовательности!
                        ESP_LOGI(TAG, "Wrong button! Expected %d, got %d", expected_led, pressed_idx);
                        s_state = SIMON_GAME_OVER;
                    }
                } 
                else if (pressed_buttons == 0) {
                    last_button_state_pressed = false;
                    write_arcade_leds(0x0000); // Гасим подтверждение
                }
                break;

            case SIMON_NEXT_LEVEL:
                game_wait_ms(500);
                last_wake_time = xTaskGetTickCount(); // Пауза перед следующим раундом
                s_state = SIMON_ADD_STEP;
                break;

            case SIMON_GAME_OVER:
                ESP_LOGI(TAG, "=== GAME OVER ===");
                ESP_LOGI(TAG, "Reached Level: %u / %u", current_level, max_levels);
                score_session_hits((uint32_t)completed_levels, (uint32_t)max_levels);
                
                write_arcade_leds(0x03FF); // Мигаем всем для индикации проигрыша
                game_wait_ms(GAME_OVER_TIMEOUT_MS);
                last_wake_time = xTaskGetTickCount(); 
                
                write_arcade_leds(0x0000);
                game_complete_if_current();
                break;
        }

        game_delay_until(&last_wake_time, frequency);
    }
}

// Реализация Игры 5: «Whack-a-Mole»
// duration_seconds - время раунда (например, 30 секунд), frequency_ms - период тика (например, 50 мс)
static void run_whack_mole_game(uint32_t duration_seconds, uint32_t frequency_ms) {
    ESP_LOGI(TAG, "Starting Game 5: Whack-a-Mole (Duration: %lu sec, Tick: %lums)", (unsigned long)duration_seconds, (unsigned long)frequency_ms);

    TickType_t last_wake_time = xTaskGetTickCount();
    const TickType_t frequency = pdMS_TO_TICKS(frequency_ms);

    typedef enum {
        MOLE_SPAWN,
        MOLE_WAIT_HIT,
        MOLE_GAME_OVER
    } mole_state_t;

    mole_state_t m_state = MOLE_SPAWN;
    
    uint16_t current_mole_mask = 0;
    uint32_t score = 0;

    // Расчет общего количества тиков на весь раунд
    uint32_t total_ticks_limit = (duration_seconds * 1000) / frequency_ms;
    uint32_t elapsed_ticks = 0;

    bool last_button_state_pressed = false;

    while (game_running_session(GAME_STATE_WHACK_MOLE)) {
        uint16_t pressed_buttons = read_arcade_buttons();

        // Общий таймер раунда тикает постоянно
        elapsed_ticks++;
        if (elapsed_ticks >= total_ticks_limit) {
            m_state = MOLE_GAME_OVER;
        }

        switch (m_state) {
            case MOLE_SPAWN: {
                // Выбираем нового случайного крота (0..9)
                int mole_idx = esp_random() % 10;
                current_mole_mask = (1 << mole_idx);

                // Зажигаем светодиод-крота
                write_arcade_leds(current_mole_mask);
                
                m_state = MOLE_WAIT_HIT;
                // ESP_LOGI(TAG, "Mole spawned at LED: %d", mole_idx);
                break;
            }

            case MOLE_WAIT_HIT:
                // Проверяем нажатия по фронту (чтобы нельзя было просто зажать кнопку)
                if (pressed_buttons > 0 && !last_button_state_pressed) {
                    last_button_state_pressed = true;

                    // Если нажали ровно на того крота, который горит
                    if (pressed_buttons == current_mole_mask) {
                        score++;
                        // ESP_LOGI(TAG, "Whack! Score: %lu", score);

                        // Крот мгновенно исчезает и появляется в новом месте
                        write_arcade_leds(0x0000);
                        m_state = MOLE_SPAWN;
                    } else {
                        // Ошибка (промах по кроту, можно добавить штраф при желании)
                        // ESP_LOGI(TAG, "Miss!");
                    }
                } 
                else if (pressed_buttons == 0) {
                    last_button_state_pressed = false;
                }
                break;

            case MOLE_GAME_OVER:
                ESP_LOGI(TAG, "=== GAME OVER ===");
                ESP_LOGI(TAG, "Time's up! Total score (Moles whacked): %lu", (unsigned long)score);
                score_session_hits((uint32_t)score, 20);
                
                write_arcade_leds(0x03FF); // Мигаем всем по окончанию
                game_wait_ms(GAME_OVER_TIMEOUT_MS);
                last_wake_time = xTaskGetTickCount();
                
                write_arcade_leds(0x0000);
                game_complete_if_current();
                break;
        }

        game_delay_until(&last_wake_time, frequency);
    }
}


// Реализация Игры 6: «Свечной тир»
// burn_time_ms - время до полного сгорания свечи (например, 2000 мс)
// game_duration_sec - общая длительность игры в секундах (например, 30 сек)
static void run_candle_shoot_game(uint32_t burn_time_ms, uint32_t game_duration_sec) {
    ESP_LOGI(TAG, "Starting Game 6: Candle Shoot (Burn time: %lums, Duration: %lus)", (unsigned long)burn_time_ms, (unsigned long)game_duration_sec);

    TickType_t last_wake_time = xTaskGetTickCount();
    const TickType_t frequency = pdMS_TO_TICKS(10) ? pdMS_TO_TICKS(10) : 1; // 10 мс


    candle_t candles[10];
    for (int i = 0; i < 10; i++) {
        candles[i].alive = true;
        candles[i].fading = false;
        candles[i].fade_timer = 0;
    }

    uint32_t total_game_ms = game_duration_sec * 1000;
    uint32_t game_timer_ms = 0;

    // Таймер случайного появления новой затухающей свечи (от 1 до 2100 мс)
    uint32_t next_spawn_target_ms = 100 + (esp_random() % 2000);
    uint32_t spawn_timer_ms = 0;

    int active_fading_candle = -1; // Какая свеча сейчас мигает (-1 если нет)
    uint32_t pwm_counter = 0;

    bool last_button_state_pressed = false;

    while (game_running_session(GAME_STATE_CANDLE_SHOOT)) {
        uint16_t pressed_buttons = read_arcade_buttons();

        // 1. Общие таймеры игры
        game_timer_ms += 10;
        spawn_timer_ms += 10;

        if (game_timer_ms >= total_game_ms) {
            // Время вышло, победа! Подсчитываем сколько свечей выжило
            int survived = 0;
            for (int i = 0; i < 10; i++) {
                if (candles[i].alive) {
                    survived++;
                }
            }
            ESP_LOGI(TAG, "=== GAME OVER ===");
            ESP_LOGI(TAG, "Time's up! Survived candles: %d / 10", survived);
            score_session_hits((uint32_t)(survived < 0 ? 0 : survived), 10);
            
            write_arcade_leds(0x03FF);
            game_wait_ms(GAME_OVER_TIMEOUT_MS);
            last_wake_time = xTaskGetTickCount();
            write_arcade_leds(0x0000);
            game_complete_if_current();
            break;
        }

        // 2. Генерация нового угасания свечи в случайный момент времени (1-3000 мс)
        if (active_fading_candle == -1 && spawn_timer_ms >= next_spawn_target_ms) {
            spawn_timer_ms = 0;
            next_spawn_target_ms = 1000 + (esp_random() % 2000);

            // Выбираем случайную живую свечу, которая еще не гаснет
            int alive_indices[10];
            int count = 0;
            for (int i = 0; i < 10; i++) {
                if (candles[i].alive && !candles[i].fading) {
                    alive_indices[count++] = i;
                }
            }

            if (count > 0) {
                int chosen = alive_indices[esp_random() % count];
                candles[chosen].fading = true;
                candles[chosen].fade_timer = 0;
                active_fading_candle = chosen;
                ESP_LOGI(TAG, "Candle #%d is dying! Save it!", chosen);
            }
        }

        // 3. Обработка сгорания активной свечи
        if (active_fading_candle != -1) {
            candles[active_fading_candle].fade_timer += 10;

            // Если игрок не успел нажать за burn_time_ms — свеча тухнет навсегда
            if (candles[active_fading_candle].fade_timer >= burn_time_ms) {
                ESP_LOGW(TAG, "Candle #%d burned out completely! (-1 life)", active_fading_candle);
                candles[active_fading_candle].alive = false;
                candles[active_fading_candle].fading = false;
                active_fading_candle = -1;

                // Проверка: если все 10 свечей потухли — проигрыш
                bool any_alive = false;
                for (int i = 0; i < 10; i++) {
                    if (candles[i].alive) {
                        any_alive = true;
                    }
                }
                if (!any_alive) {
                    ESP_LOGI(TAG, "=== GAME OVER ===");
                    ESP_LOGW(TAG, "All candles burned out!");
                    score_session_hits(0, 10); // все сгорели = ноль
                    write_arcade_leds(0x0000);
                    game_wait_ms(GAME_OVER_TIMEOUT_MS);
                    last_wake_time = xTaskGetTickCount();
                    game_complete_if_current();
                    break;
                }
            }
        }

        // 4. Обработка нажатий игрока (спасение свечи)
        if (pressed_buttons > 0 && !last_button_state_pressed) {
            last_button_state_pressed = true;

            for (int i = 0; i < 10; i++) {
                if (pressed_buttons & (1 << i)) {
                    // Если нажали на ту самую свечу, которая гасла — спасли её!
                    if (i == active_fading_candle) {
                        ESP_LOGI(TAG, "Candle #%d saved!", i);
                        candles[i].fading = false;
                        candles[i].fade_timer = 0;
                        active_fading_candle = -1;
                    }
                }
            }
        } 
        else if (pressed_buttons == 0) {
            last_button_state_pressed = false;
        }

        // 5. Формирование маски светодиодов и Программный ШИМ для мигания
        pwm_counter += 10;
        if (pwm_counter >= 100) { // период PWM 100 мс
            pwm_counter = 0;
        }
        uint16_t current_led_mask = 0; // ОБЯЗАТЕЛЬНО обнуляем маску в начале каждого тика!
        for (int i = 0; i < 10; i++) {
            if (candles[i].alive) {
                if (candles[i].fading) {
                    // Вычисляем процент сгорания свечи (от 0.0 до 1.0)
                    // fade_timer растет от 0 до burn_time_ms
                    float burn_progress = (float)candles[i].fade_timer / (float)burn_time_ms;
                    if (burn_progress > 1.0f) {
                        burn_progress = 1.0f;
                    }

                    // Яркость падает от 90% в начале до 10% в конце сгорания
                    // 0.9 - (0.8 * burn_progress)
                    float target_brightness = 0.9f - (0.8f * burn_progress);

                    // Программный ШИМ: пороговое сравнение счетчика с яркостью (от 0 до 100)
                    int threshold = (int)(target_brightness * 100.0f);
                    if (pwm_counter < (uint32_t)threshold) {
                        current_led_mask |= (1 << i);
                    }
                } else {
                    // Обычная живая свеча горит на 100% яркости
                    current_led_mask |= (1 << i);
                }
            }
        }

        write_arcade_leds(current_led_mask);

        game_delay_until(&last_wake_time, frequency);
    }
}

// Реализация Игры 7: «Тайный код» (Mastermind)
// code_length - длина секретного кода (1-7)
// max_inputs_per_round - сколько кнопок игрок может нажать за одну попытку
// game_duration_sec - общее время игры в секундах (например, 60)
// frequency_ms - частота опроса (например, 50 мс)
static void run_secret_code_game(uint8_t code_length, uint8_t max_inputs_per_round, uint32_t game_duration_sec, uint32_t frequency_ms) {
    ESP_LOGI(TAG, "Starting Game 7: Secret Code (Length: %u, Max inputs: %u, Duration: %lus)", 
             code_length, max_inputs_per_round, (unsigned long)game_duration_sec);

    TickType_t last_wake_time = xTaskGetTickCount();
    const TickType_t frequency = pdMS_TO_TICKS(frequency_ms);

    typedef enum {
        CODE_GENERATE_NEW,
        CODE_WAIT_INPUT,
        CODE_SHOW_FEEDBACK,
        CODE_WIN,
        CODE_GAME_OVER
    } code_state_t;

    code_state_t c_state = CODE_GENERATE_NEW;
    code_length = (code_length > 7) ? 7 : code_length;
    // Одна попытка должна содержать ровно столько кнопок, сколько в коде.
    max_inputs_per_round = code_length;
    uint32_t cracked_codes = 0;
    uint8_t secret_code[10];    // Массив секретного кода (значения 0..9 для кнопок)
    uint8_t player_input[10];   // Массив текущего ввода игрока
    uint8_t input_count = 0;

    uint32_t total_game_ms = game_duration_sec * 1000;
    uint32_t elapsed_game_ms = 0;
    uint32_t feedback_timer_ticks = 0;

    bool last_button_state_pressed = false;
    uint16_t feedback_led_mask = 0;
    uint16_t blinking_led_mask = 0;
    
    int pwm_counter = 0;
    bool pwm_state = false;

    while (game_running_session(GAME_STATE_SECRET_CODE)) {
        uint16_t pressed_buttons = read_arcade_buttons();

        // Общий таймер игры
        elapsed_game_ms += frequency_ms;
        if (elapsed_game_ms >= total_game_ms) {
            ESP_LOGI(TAG, "=== GAME OVER (TIMEOUT) ===");
            c_state = CODE_GAME_OVER;
        }

        switch (c_state) {
            case CODE_GENERATE_NEW: {
                // Генерируем уникальный секретный код из code_length элементов (без повторов)
                bool used[10] = {false};
                for (int i = 0; i < code_length; i++) {
                    int val;
                    do {
                        val = esp_random() % 10;
                    } while (used[val]);
                    used[val] = true;
                    secret_code[i] = (uint8_t)val;
                }
                
                ESP_LOGI(TAG, "New secret code generated! (Length: %u)", code_length);
                // Для отладки можно вывести в лог:
                // ESP_LOGI(TAG, "Secret: %d %d %d...", secret_code[0], secret_code[1], secret_code[2]);

                input_count = 0;
                for(int i=0; i<code_length; i++) player_input[i] = 255;
                
                write_arcade_leds(0x0000);
                c_state = CODE_WAIT_INPUT;
                break;
            }

            case CODE_WAIT_INPUT:
                // Ждем пока игрок наберет ровно max_inputs_per_round кнопок
                if (pressed_buttons > 0 && !last_button_state_pressed) {
                    last_button_state_pressed = true;

                    // Определяем номер нажатой кнопки
                    int pressed_idx = -1;
                    for (int i = 0; i < 10; i++) {
                        if (pressed_buttons & (1 << i)) {
                            pressed_idx = i;
                            break;
                        }
                    }

                    if (pressed_idx != -1 && input_count < max_inputs_per_round) {
                        player_input[input_count] = (uint8_t)pressed_idx;
                        input_count++;
                        ESP_LOGI(TAG, "Input added: %d (Total: %u/%u)", pressed_idx, input_count, max_inputs_per_round);

                        // Подсвечиваем то, что уже ввел игрок
                        uint16_t current_mask = 0;
                        for(int i=0; i<input_count; i++) {
                            current_mask |= (1 << player_input[i]);
                        }
                        write_arcade_leds(current_mask);

                        // Если набрали нужное количество — переходим к проверке
                        if (input_count >= max_inputs_per_round) {
                            c_state = CODE_SHOW_FEEDBACK;
                            feedback_timer_ticks = 0;
                        }
                    }
                } 
                else if (pressed_buttons == 0) {
                    last_button_state_pressed = false;
                }
                break;

            case CODE_SHOW_FEEDBACK: {
                // Анализируем совпадения (Mastermind логика)
                feedback_led_mask = 0;   // Точные попадания (горят постоянно)
                blinking_led_mask = 0;   // Угаданы, но не на своих местах (будут мигать)

                bool secret_matched[10] = {false};
                bool input_matched[10] = {false};

                // 1. Проверяем точные совпадения (на своих местах)
                for (int i = 0; i < max_inputs_per_round && i < code_length; i++) {
                    if (player_input[i] == secret_code[i]) {
                        feedback_led_mask |= (1 << player_input[i]);
                        secret_matched[i] = true;
                        input_matched[i] = true;
                    }
                }

                // Проверка на победу (если все элементы угаданы точно)
                int exact_hits = 0;
                for(int i=0; i<code_length; i++) {
                    if ((feedback_led_mask & (1 << secret_code[i]))) {
                        exact_hits++;
                    }
                }

                if (exact_hits == code_length) {
                    ESP_LOGI(TAG, "CODE CRACKED! Generating next code...");
                    cracked_codes++;
                    c_state = CODE_WIN;
                    break;
                }

                // 2. Проверяем частичные совпадения (не на своих местах)
                for (int i = 0; i < max_inputs_per_round; i++) {
                    if (input_matched[i]) {
                        continue;
                    }
                    for (int j = 0; j < code_length; j++) {
                        if (secret_matched[j]) {
                            continue;
                        }
                        if (player_input[i] == secret_code[j]) {
                            blinking_led_mask |= (1 << player_input[i]);
                            secret_matched[j] = true;
                            input_matched[i] = true;
                            break;
                        }
                    }
                }

                // Показываем подсказки в течение 2 секунд (при frequency_ms = 50мс это 40 тиков)
                feedback_timer_ticks++;
                
                pwm_counter++;
                if (pwm_counter >= 10) { // Частота мигания
                    pwm_counter = 0;
                    pwm_state = !pwm_state;
                }

                uint16_t render_mask = feedback_led_mask;
                if (pwm_state) {
                    render_mask |= blinking_led_mask;
                }
                write_arcade_leds(render_mask);

                if (feedback_timer_ticks > (2000 / frequency_ms)) {
                    // Сбрасываем попытку и даем ввести заново
                    input_count = 0;
                    for(int i=0; i<code_length; i++) player_input[i] = 255;
                    write_arcade_leds(0x0000);
                    c_state = CODE_WAIT_INPUT;
                }
                break;
            }

            case CODE_WIN:
                // Успешный подбор — короткая пауза и генерация нового кода
                write_arcade_leds(0x03FF);
                game_wait_ms(500);
                last_wake_time = xTaskGetTickCount();
                c_state = CODE_GENERATE_NEW;
                break;

            case CODE_GAME_OVER:
                ESP_LOGI(TAG, "=== GAME OVER === (cracked: %lu)", (unsigned long)cracked_codes);
                score_session_hits(cracked_codes, 3);
                write_arcade_leds(0x0000);
                game_wait_ms(GAME_OVER_TIMEOUT_MS);
                last_wake_time = xTaskGetTickCount();
                game_complete_if_current();
                break;
        }

        game_delay_until(&last_wake_time, frequency);
    }
}

// Реализация Игры 8: «Зеркальное отражение»
// rounds - количество раундов
// timeout_sec - таймер ожидания ответа на раунд (например, 3 секунды)
// frequency_ms - частота опроса (например, 50 мс)
static void run_mirror_game(uint8_t rounds, uint32_t timeout_sec, uint32_t frequency_ms) {
    ESP_LOGI(TAG, "Starting Game 8: Mirror Reflection (Rounds: %u, Timeout: %lus)", rounds, (unsigned long)timeout_sec);

    TickType_t last_wake_time = xTaskGetTickCount();
    const TickType_t frequency = pdMS_TO_TICKS(frequency_ms);


    mirror_state_t m_state = MIRROR_SPAWN;

    uint8_t current_round = 0;
    uint16_t target_display_mask = 0;  // Что горит на экране
    uint16_t target_expected_mask = 0; // Что должен нажать игрок

    uint32_t round_ticks_counter = 0;
    uint32_t max_round_ticks = (timeout_sec * 1000) / frequency_ms;
    uint32_t score = 0;

    while (game_running_session(GAME_STATE_MIRROR)) {
        uint16_t pressed_buttons = read_arcade_buttons();

        switch (m_state) {
            case MIRROR_SPAWN: {
                if (current_round >= rounds) {
                    m_state = MIRROR_GAME_OVER;
                    break;
                }

                current_round++;
                round_ticks_counter = 0;

                // 1. Выбираем сторону источника: 0 = левая зона (биты 0..4), 1 = правая зона (биты 5..9)
                int source_side = esp_random() % 2;
                
                // 2. Выбираем случайную точку (индекс 0..4 внутри креста «X»)
                uint8_t point_idx = esp_random() % 5;

                target_display_mask = 0;
                target_expected_mask = 0;

                if (source_side == 0) {
                    // Источник слева (0..4), значит зеркальный ответ ждем справа (5..9)
                    target_display_mask = (1 << point_idx);
                    target_expected_mask = (1 << (5 + point_idx));
                } else {
                    // Источник справа (5..9), значит зеркальный ответ ждем слева (0..4)
                    target_display_mask = (1 << (5 + point_idx));
                    target_expected_mask = (1 << point_idx);
                }

                // Зажигаем точку на панели
                write_arcade_leds(target_display_mask);
                m_state = MIRROR_WAIT_INPUT;
                
                ESP_LOGI(TAG, "Round %u/%u: Light on %s side, index %u", 
                         current_round, rounds, source_side == 0 ? "LEFT" : "RIGHT", point_idx);
                break;
            }

            case MIRROR_WAIT_INPUT:
                round_ticks_counter++;

                // Проверяем нажатия игрока (строгое совпадение маски зеркальной точки)
                if (pressed_buttons > 0) {
                    if (pressed_buttons == target_expected_mask) {
                        score++;
                        ESP_LOGI(TAG, "Correct! Score: %u", (unsigned)score);
                        
                        // Краткая подсветка успеха (мигаем всем)
                        write_arcade_leds(0x03FF);
                        game_wait_ms(150);
                        last_wake_time = xTaskGetTickCount();
                        
                        m_state = MIRROR_SPAWN;
                    }
                }

                // Таймаут раунда истек
                if (round_ticks_counter >= max_round_ticks) {
                    ESP_LOGW(TAG, "Round %u timeout!", current_round);
                    m_state = MIRROR_SPAWN; 
                }
                break;

            case MIRROR_GAME_OVER:
                ESP_LOGI(TAG, "=== GAME OVER ===");
                ESP_LOGI(TAG, "Final Score: %u / %u", (unsigned)score, rounds);
                score_session_hits(score, rounds);
                
                write_arcade_leds(0x03FF);
                game_wait_ms(GAME_OVER_TIMEOUT_MS);
                last_wake_time = xTaskGetTickCount();
                
                write_arcade_leds(0x0000);
                game_complete_if_current();
                break;
        }

        game_delay_until(&last_wake_time, frequency);
    }
}


// Реализация Игры 8: «Светофор» (Go/No-Go)
// rounds - количество раундов (цепочек мишеней)
// hit_timeout_sec - время ожидания нажатия на зеленую мишень
// frequency_ms - частота опроса (например, 50 мс)
static void run_traffic_light_game(uint8_t rounds, uint32_t hit_timeout_sec, uint32_t frequency_ms) {
    ESP_LOGI(TAG, "Starting Game 9: Traffic Light (Rounds: %u, Hit timeout: %lums)", rounds, (unsigned long)hit_timeout_sec);

    TickType_t last_wake_time = xTaskGetTickCount();
    const TickType_t frequency = pdMS_TO_TICKS(frequency_ms);


    tl_state_t tl_state = TL_NEW_CHAIN_SETUP;

    uint8_t current_round = 0;
    uint8_t current_chain_length = 0; // Рандомная длина от 3 до 8
    uint8_t current_step_in_chain = 0;
    
    uint16_t current_target_mask = 0;
    
    uint32_t step_ticks_counter = 0;
    uint32_t max_step_ticks = hit_timeout_sec / frequency_ms; // параметр в мс
    
    uint32_t score = 0;
    uint32_t penalties = 0;

    bool last_button_state_pressed = false;
    
    int pwm_counter = 0;
    bool pwm_state = false;

    while (game_running_session(GAME_STATE_TRAFFIC_LIGHT)) {
        uint16_t pressed_buttons = read_arcade_buttons();

        switch (tl_state) {
            case TL_NEW_CHAIN_SETUP: {
                if (current_round >= rounds) {
                    tl_state = TL_GAME_OVER;
                    break;
                }

                current_round++;
                current_step_in_chain = 0;
                
                // Рандомная длина цепочки от 3 до 8
                current_chain_length = 3 + (esp_random() % 6);
                
                ESP_LOGI(TAG, "--- Round %u/%u: Chain length %u ---", current_round, rounds, current_chain_length);
                tl_state = TL_GO_SPAWN_TARGET;
                break;
            }

            case TL_GO_SPAWN_TARGET: {
                if (current_step_in_chain >= current_chain_length) {
                    // Цепочка успешно завершена, переходим к следующему раунду
                    game_wait_ms(300);
                    last_wake_time = xTaskGetTickCount();
                    tl_state = TL_NEW_CHAIN_SETUP;
                    break;
                }

                current_step_in_chain++;
                step_ticks_counter = 0;

                // С вероятностью 20% на любом шаге может внезапно выпасть «Красный свет» (No-Go)
                // кроме самого первого шага цепочки
                if (current_step_in_chain > 1 && (esp_random() % 100 < 20)) {
                    tl_state = TL_NO_GO_SIGNAL;
                    ESP_LOGW(TAG, "NO-GO SIGNAL! Stop pressing!");
                    break;
                }

                // Выбираем случайный светодиод от 0 до 9 (обе панели «X»)
                int target_idx = esp_random() % 10;
                current_target_mask = (1 << target_idx);

                write_arcade_leds(current_target_mask);
                tl_state = TL_GO_WAIT_HIT;
                break;
            }

            case TL_GO_WAIT_HIT: {
                step_ticks_counter++;

                // Фиксация нажатия по фронту
                if (pressed_buttons > 0 && !last_button_state_pressed) {
                    last_button_state_pressed = true;

                    if (pressed_buttons == current_target_mask) {
                        // Успех! Попали в зеленую цель
                        score++;
                        write_arcade_leds(0x0000);
                        tl_state = TL_GO_SPAWN_TARGET; // Идем к следующей точке цепочки
                    } else {
                        // Ошибка: нажали не ту кнопку
                        penalties++;
                        ESP_LOGI(TAG, "Wrong button hit! Penalties: %u", (unsigned)penalties);
                    }
                } 
                else if (pressed_buttons == 0) {
                    last_button_state_pressed = false;
                }

                // Таймаут ожидания реакции
                if (step_ticks_counter >= max_step_ticks) {
                    ESP_LOGW(TAG, "Hit timeout! Missed target.");
                    penalties++;
                    tl_state = TL_GO_SPAWN_TARGET; // Пропускаем шаг
                }
                break;
            }

            case TL_NO_GO_SIGNAL: {
                // Режим «Стой / Не нажимай»: все диоды часто мигают (сигнал запрета) на 1.5 секунды (30 тиков по 50мс)
                step_ticks_counter++;
                
                pwm_counter++;
                if (pwm_counter >= 5) { // Частое мигание
                    pwm_counter = 0;
                    pwm_state = !pwm_state;
                }

                write_arcade_leds(pwm_state ? 0x03FF : 0x0000);

                // Если игрок по инерции нажал хоть одну кнопку во время запрета — штраф!
                if (pressed_buttons > 0 && !last_button_state_pressed) {
                    last_button_state_pressed = true;
                    penalties += 2; // Двойной штраф за нарушение стоп-сигнала
                    ESP_LOGW(TAG, "FOUL! Pressed during NO-GO! Penalties: %u", (unsigned)penalties);
                } 
                else if (pressed_buttons == 0) {
                    last_button_state_pressed = false;
                }

                // Длительность сигнала No-Go вышла (например, 1500 мс = 30 тиков при 50мс)
                if (step_ticks_counter >= (1500 / frequency_ms)) {
                    write_arcade_leds(0x0000);
                    game_wait_ms(200);
                    last_wake_time = xTaskGetTickCount();
                    tl_state = TL_GO_SPAWN_TARGET; // Возвращаемся к обычному режиму
                }
                break;
            }

            case TL_GAME_OVER: {
                ESP_LOGI(TAG, "=== GAME OVER ===");
                ESP_LOGI(TAG, "Successful hits: %u", (unsigned)score);
                score_session_hits(score, score + penalties);
                ESP_LOGI(TAG, "Total penalties: %u", (unsigned)penalties);

                write_arcade_leds(0x03FF);
                game_wait_ms(GAME_OVER_TIMEOUT_MS);
                last_wake_time = xTaskGetTickCount();

                write_arcade_leds(0x0000);
                game_complete_if_current();
                break;
            }
        }

        game_delay_until(&last_wake_time, frequency);
    }
}



// Функция сложной трансформации состояния системы по нажатию кнопки (0..9)
static uint16_t apply_circuit_transformation(uint8_t btn_idx, uint16_t current_state) {
    uint16_t new_state = current_state;

    switch (btn_idx) {
        case 0: // Левый верхний: инвертирует сам себя
            new_state ^= (1 << 0);
            break;

        case 1: { // Правый верхний: меняет местами бит 0 и бит 4
            bool b0 = (new_state & (1 << 0)) != 0;
            bool b4 = (new_state & (1 << 4)) != 0;
            if (b4) {
                new_state |= (1 << 0);
            } else {
                new_state &= ~(1 << 0);
            }
            if (b0) {
                new_state |= (1 << 4);
            } else {
                new_state &= ~(1 << 4);
            }
            break;
        }

        case 2: { // Центральный: циклический сдвиг битов 0..4 на 1 позицию влево
            uint16_t low_nibble = new_state & 0x001F; // маска первых 5 диодов
            low_nibble = (low_nibble << 1) | (low_nibble >> 4);
            new_state = (new_state & 0xFFE0) | (low_nibble & 0x001F);
            break;
        }

        case 3: { // Левый нижний: меняет местами бит 2 и бит 4
            bool b2 = (new_state & (1 << 2)) != 0;
            bool b4 = (new_state & (1 << 4)) != 0;
            if (b4) {
                new_state |= (1 << 2);
            } else {
                new_state &= ~(1 << 2);
            }
            if (b2) {
                new_state |= (1 << 4);
            } else {
                new_state &= ~(1 << 4);
            }
            break;
        }

        case 4: { // Правый нижний (сложная кнопка): зажигает или тушит случайную пару диодов
            int p1 = esp_random() % 10;
            int p2;
            do {
                p2 = esp_random() % 10;
            } while (p2 == p1);
            new_state ^= (1 << p1);
            new_state ^= (1 << p2);
            break;
        }

        default: {
            // Для остальных кнопок (5-9 на второй панели) — зеркальные или крестовые переключения соседей
            int target = btn_idx % 10;
            new_state ^= (1 << target);
            if (target > 0) {
                new_state ^= (1 << (target - 1));
            }
            if (target < 9) {
                new_state ^= (1 << (target + 1));
            }
            break;
        }
    }

    return new_state;
}

// Реализация Игры 12: «Электрическая цепь»
// target_count - количество диодов в целевом паттерне (например, 4)
// timeout_sec - общее время на решение головоломки (например, 30 секунд)
// frequency_ms - частота опроса (например, 50 мс)
static void run_electric_circuit_game(uint8_t target_count, uint32_t timeout_sec, uint32_t frequency_ms) {
    ESP_LOGI(TAG, "Starting Game 10: Electric Circuit (Target count: %u, Timeout: %lus)", target_count, (unsigned long)timeout_sec);

    TickType_t last_wake_time = xTaskGetTickCount();
    const TickType_t frequency = pdMS_TO_TICKS(frequency_ms);

    typedef enum {
        CIRCUIT_SHOW_TARGET,
        CIRCUIT_PLAYING,
        CIRCUIT_VICTORY,
        CIRCUIT_GAME_OVER
    } circuit_state_t;

    circuit_state_t c_state = CIRCUIT_SHOW_TARGET;

    uint16_t target_mask = 0;
    uint16_t player_mask = 0;

    uint32_t show_timer_ticks = 0;
    uint32_t max_show_ticks = 3000 / frequency_ms; // 3 секунды показа паттерна

    uint32_t game_timer_ticks = 0;
    uint32_t max_game_ticks = (timeout_sec * 1000) / frequency_ms;

    bool last_button_state_pressed = false;

    while (game_running_session(GAME_STATE_ELECTRIC_CIRCUIT)) {
        uint16_t pressed_buttons = read_arcade_buttons();

        switch (c_state) {
            case CIRCUIT_SHOW_TARGET: {
                // 1. Генерируем случайный целевой паттерн из target_count диодов
                target_mask = 0;
                int generated = 0;
                while (generated < target_count && target_count <= 10) {
                    int idx = esp_random() % 10;
                    if (!(target_mask & (1 << idx))) {
                        target_mask |= (1 << idx);
                        generated++;
                    }
                }

                ESP_LOGI(TAG, "Target pattern generated. Memorize it for 3 seconds!");
                write_arcade_leds(target_mask);

                show_timer_ticks = 0;
                player_mask = 0; // Игрок начинает с пустой панели
                c_state = CIRCUIT_PLAYING; // Переходим в фазу игры, но первые 3 сек показываем цель
                break;
            }

            case CIRCUIT_PLAYING: {
                show_timer_ticks++;
                game_timer_ticks++;

                // Первые 3 секунды держим подсказку (целевой паттерн) горящей
                if (show_timer_ticks <= max_show_ticks) {
                    write_arcade_leds(target_mask);
                    break; // Пока идет показ, нажимать нельзя
                } else if (show_timer_ticks == max_show_ticks + 1) {
                    // Время показа вышло — гасим всё, игрок должен восстановить по памяти
                    ESP_LOGI(TAG, "Pattern hidden! Solve the circuit.");
                    write_arcade_leds(player_mask);
                }

                // Общий таймаут игры исчерпан
                if (game_timer_ticks >= max_game_ticks) {
                    ESP_LOGW(TAG, "Time's up! Circuit failed.");
                    score_session_hits(0, 1); // не собрал = ноль
                    c_state = CIRCUIT_GAME_OVER;
                    break;
                }

                // Обработка нажатий кнопок игрока по фронту
                if (pressed_buttons > 0 && !last_button_state_pressed) {
                    last_button_state_pressed = true;

                    // Находим нажатую кнопку (бит 0..9)
                    int pressed_btn = -1;
                    for (int i = 0; i < 10; i++) {
                        if (pressed_buttons & (1 << i)) {
                            pressed_btn = i;
                            break;
                        }
                    }

                    if (pressed_btn != -1) {
                        // Применяем сложную трансформацию схемы
                        player_mask = apply_circuit_transformation(pressed_btn, player_mask);
                        write_arcade_leds(player_mask);
                        ESP_LOGI(TAG, "Button %d pressed. Circuit updated.", pressed_btn);

                        // Проверяем, совпал ли текущий узор игрока с целевым паттерном
                        if (player_mask == target_mask) {
                            ESP_LOGI(TAG, "CIRCUIT SOLVED SUCCESSFULLY!");
                            score_session_win(true);
                            c_state = CIRCUIT_VICTORY;
                        }
                    }
                } 
                else if (pressed_buttons == 0) {
                    last_button_state_pressed = false;
                }
                break;
            }

            case CIRCUIT_VICTORY: {
                // Победное мигание
                write_arcade_leds(0x03FF);
                game_wait_ms(500);
                last_wake_time = xTaskGetTickCount();
                write_arcade_leds(0x0000);
                game_wait_ms(500);
                last_wake_time = xTaskGetTickCount();
                
                // Возврат в меню или новый раунд
                game_complete_if_current();
                break;
            }

            case CIRCUIT_GAME_OVER: {
                ESP_LOGI(TAG, "=== GAME OVER ===");
                write_arcade_leds(0x03FF); // Индикация поражения
                game_wait_ms(GAME_OVER_TIMEOUT_MS);
                last_wake_time = xTaskGetTickCount();

                write_arcade_leds(0x0000);
                game_complete_if_current();
                break;
            }
        }

        game_delay_until(&last_wake_time, frequency);
    }
}

// Реализация Игры 13: «Погоня за волной» (Wave Chase)
// rounds - общее число успешных раундов для победы
// initial_speed_ticks - начальная скорость (сколько тиков горит один диод, например, 30 тиков по 10мс = 300мс)
// speed_step_ticks - на сколько тиков ускоряется волна в каждом новом раунде
// width - ширина волны (от 1 до 3 диодов)
static void run_wave_chase_game(uint8_t rounds, uint32_t initial_speed_ticks, uint32_t speed_step_ticks,uint8_t width) {
    ESP_LOGI(TAG, "Starting Game 11: Wave Chase (Rounds: %u, Init speed: %lu ticks)", rounds, (unsigned long)initial_speed_ticks);
    if (width < 1) {
        width = 1;
    }
    if (width > 3) {
        width = 3;
    }
    TickType_t last_wake_time = xTaskGetTickCount();
    const TickType_t frequency = pdMS_TO_TICKS(10); // Базовый тик логики 10 мс для плавной волны


    wave_state_t w_state = WAVE_STEP_RUN;

    uint8_t current_round = 1;
    int8_t current_led_idx = 0;   // Голова волны (0 до 9)
    int8_t direction = 1;         // 1 = движение вправо (0->9), -1 = движение влево (9->0)
    uint32_t step_ticks_counter = 0;
    
    int32_t current_speed = (int32_t)initial_speed_ticks;
    uint32_t score = 0;
    uint32_t fails_count = 0;
    bool wave_hit_this_step = false;
    bool last_button_state_pressed = false;

    while (game_running_session(GAME_STATE_WAVE_CHASE)) {
        uint16_t pressed_buttons = read_arcade_buttons();

        // Формируем маску волны с учетом ширины (1-3 диода) и направления хвоста
        uint16_t wave_mask = 0;
        for (uint8_t i = 0; i < width; i++) {
            int idx = current_led_idx - (direction * i);
            if (idx >= 0 && idx <= 9) {
                wave_mask |= (1 << idx);
            }
        }

        switch (w_state) {
            case WAVE_STEP_RUN: {
                step_ticks_counter++;

                // Проверяем попадание игрока в текущую волну
                if (pressed_buttons > 0 && !last_button_state_pressed) {
                    last_button_state_pressed = true;

                    // Если нажата кнопка, входящая в активную зону волны
                    if ((pressed_buttons & wave_mask) != 0 && (pressed_buttons & ~wave_mask) == 0) {
                        if (!wave_hit_this_step) {
                            score++;
                            wave_hit_this_step = true;
                            ESP_LOGI(TAG, "Hit wave! Score: %u", (unsigned)score);
                        }
                    } else {
                        fails_count++;
                        ESP_LOGW(TAG, "Miss or wrong button! Fails: %u", (unsigned)fails_count);
                        write_arcade_leds(0x03FF); // Индикация ошибки миганием
                        game_wait_ms(100);
                        last_wake_time = xTaskGetTickCount();
                    }
                } 
                else if (pressed_buttons == 0) {
                    last_button_state_pressed = false;
                }

                // Автоматическое перемещение волны по таймеру скорости
                if (step_ticks_counter >= (uint32_t)current_speed) {
                    step_ticks_counter = 0;
                    if (!wave_hit_this_step) {
                        fails_count++;
                    }
                    wave_hit_this_step = false;
                    current_led_idx += direction;

                    // Если дошли до правого края (9) — разворачиваемся налево
                    if (current_led_idx > 9) {
                        current_led_idx = 9;
                        direction = -1;
                        ESP_LOGI(TAG, "Wave reached end (9), turning back left.");
                    } 
                    // Если после разворота вернулись в начало (0) — цикл завершен!
                    else if (current_led_idx < 0) {
                        current_led_idx = 0;
                        direction = 1;
                        w_state = WAVE_ROUND_SUCCESS;
                        break;
                    }
                }

                // Отображаем текущую волну на светодиодах
                write_arcade_leds(wave_mask);
                break;
            }

            case WAVE_ROUND_SUCCESS: {
                ESP_LOGI(TAG, "Round %u completed (Full ping-pong cycle)!", current_round);
                
                write_arcade_leds(0x03FF);
                game_wait_ms(300);
                last_wake_time = xTaskGetTickCount();

                current_round++;
                if (current_round > rounds) {
                    w_state = WAVE_GAME_OVER;
                    break;
                }

                // Ускоряем волну в новом раунде (но не быстрее 5 тиков)
                current_speed -= (int32_t)speed_step_ticks;
                if (current_speed < 5) {
                    current_speed = 5;
                }

                current_led_idx = 0;
                direction = 1;
                step_ticks_counter = 0;
                w_state = WAVE_STEP_RUN;
                break;
            }

            case WAVE_GAME_OVER: {
                ESP_LOGI(TAG, "=== GAME OVER ===");
                ESP_LOGI(TAG, "Completed all %u rounds! Score: %u, Fails: %u", rounds, (unsigned)score, (unsigned)fails_count);
                score_session_hits(score, score + fails_count);

                write_arcade_leds(0x03FF);
                game_wait_ms(GAME_OVER_TIMEOUT_MS);
                last_wake_time = xTaskGetTickCount();

                write_arcade_leds(0x0000);
                game_complete_if_current();
                break;
            }
        }

        game_delay_until(&last_wake_time, frequency);
    }
}


// Генерация маски ровно из 2 случайных уникальных диодов в пределах заданного диапазона (offset: 0 или 5)
static uint16_t generate_two_random_dots(uint8_t offset) {
    uint8_t d1 = esp_random() % 5;
    uint8_t d2;
    do {
        d2 = esp_random() % 5;
    } while (d2 == d1);

    return (1 << (offset + d1)) | (1 << (offset + d2));
}

// Реализация Игры 14: «Штурман и Пилот» (Pilot & Navigator)
// rounds - количество успешных этапов Пилота для победы
// pilot_interval_ms - как часто у Пилота меняется требуемая комбинация (например, 3000 мс)
// navigator_interval_ms - как часто у Штурмана вспыхивают новые мишени (например, 1000 мс — чаще)
// frequency_ms - частота опроса задачи (например, 50 мс)
static void run_pilot_navigator_game(uint8_t rounds, uint32_t pilot_interval_ms, uint32_t navigator_interval_ms, uint32_t frequency_ms) {
    ESP_LOGI(TAG, "Starting Game 14: Pilot & Navigator (Rounds: %u, Pilot int: %lums, Nav int: %lums)", 
             rounds, (unsigned long)pilot_interval_ms, (unsigned long)navigator_interval_ms);

    TickType_t last_wake_time = xTaskGetTickCount();
    const TickType_t frequency = pdMS_TO_TICKS(frequency_ms);

    typedef enum {
        PN_PLAYING,
        PN_GAME_OVER
    } pn_state_t;

    pn_state_t pn_state = PN_PLAYING;

    uint8_t pilot_rounds_completed = 0;
    uint32_t pilot_ticks_counter = 0;
    uint32_t nav_ticks_counter = 0;

    uint32_t pilot_limit_ticks = pilot_interval_ms / frequency_ms;
    uint32_t nav_limit_ticks = navigator_interval_ms / frequency_ms;

    // Целевые маски для левой (Пилот 0-4) и правой (Штурман 5-9) панелей
    uint16_t pilot_target_mask = generate_two_random_dots(0);
    uint16_t nav_target_mask = generate_two_random_dots(5);

    uint32_t pilot_fails = 0;
    uint32_t nav_successes = 0;
    uint32_t nav_opportunities = 0;

    bool last_button_state_pressed = false;

    while (game_running_session(GAME_STATE_PILOT_NAVIGATOR)) {
        uint16_t pressed_buttons = read_arcade_buttons();

        switch (pn_state) {
            case PN_PLAYING: {
                pilot_ticks_counter++;
                nav_ticks_counter++;

                // 1. Таймер Штурмана (правая панель 5-9) срабатывает чаще
                if (nav_ticks_counter >= nav_limit_ticks) {
                    nav_ticks_counter = 0;
                    nav_opportunities++;
                    // Штурман получает новую комбинацию из 2 точек справа
                    nav_target_mask = generate_two_random_dots(5);
                    // ESP_LOGI(TAG, "Navigator target updated");
                }

                // 2. Таймер Пилота (левая панель 0-4)
                if (pilot_ticks_counter >= pilot_limit_ticks) {
                    pilot_ticks_counter = 0;

                    // Проверяем, удерживал ли игрок нужную комбинацию Пилота всё это время
                    uint16_t left_pressed = pressed_buttons & 0x001F; // Биты 0-4
                    if (left_pressed == pilot_target_mask) {
                        pilot_rounds_completed++;
                        ESP_LOGI(TAG, "Pilot stage success! (%u/%u)", pilot_rounds_completed, rounds);
                    } else {
                        pilot_fails++;
                        ESP_LOGW(TAG, "Pilot failed to hold balance! Fails: %u", (unsigned)pilot_fails);
                    }

                    // Проверка завершения игры по раундам Пилота
                    if (pilot_rounds_completed >= rounds) {
                        pn_state = PN_GAME_OVER;
                        break;
                    }

                    // Пилот получает новую задачу баланса слева
                    pilot_target_mask = generate_two_random_dots(0);
                }

                // 3. Интерактивная обработка Штурмана (если игрок нажал правую цель)
                uint16_t right_pressed = pressed_buttons & 0x03E0; // Биты 5-9
                if (right_pressed == nav_target_mask && !last_button_state_pressed) {
                    last_button_state_pressed = true;
                    nav_successes++;
                    nav_opportunities++;
                    nav_target_mask = generate_two_random_dots(5);
                    nav_ticks_counter = 0;
                } else if (right_pressed == 0) {
                    last_button_state_pressed = false;
                }

                // 4. Объединяем вывод обеих задач на светодиоды
                // Левая часть (0-4) показывает задачу Пилота, правая (5-9) — вспышки Штурмана
                uint16_t combined_display_mask = pilot_target_mask | nav_target_mask;
                write_arcade_leds(combined_display_mask);

                break;
            }

            case PN_GAME_OVER: {
                ESP_LOGI(TAG, "=== GAME OVER ===");
                ESP_LOGI(TAG, "Pilot completed rounds: %u/%u (Fails: %u)", pilot_rounds_completed, rounds, (unsigned)pilot_fails);
                score_session_hits((uint32_t)pilot_rounds_completed + nav_successes,
                                   (uint32_t)pilot_rounds_completed + pilot_fails + nav_opportunities);
                ESP_LOGI(TAG, "Navigator total hits: %u", (unsigned)nav_successes);

                write_arcade_leds(0x03FF);
                game_wait_ms(GAME_OVER_TIMEOUT_MS);
                last_wake_time = xTaskGetTickCount();

                write_arcade_leds(0x0000);
                game_complete_if_current();
                break;
            }
        }

        game_delay_until(&last_wake_time, frequency);
    }
}




// Реализация Игры 13: «Ритм» (метроном)
// beats - ударов в партии (например, 16), start_interval_ms - стартовый темп
// (например, 900 мс), min_interval_ms - предел ускорения (например, 300 мс),
// frequency_ms - частота опроса (например, 10 мс).
static void run_rhythm_game(uint8_t beats, uint32_t start_interval_ms, uint32_t min_interval_ms, uint32_t frequency_ms) {
    ESP_LOGI(TAG, "Starting Game 13: Rhythm (Beats: %u, Start: %lums, Min: %lums)",
             beats, (unsigned long)start_interval_ms, (unsigned long)min_interval_ms);

    TickType_t last_wake_time = xTaskGetTickCount();
    const TickType_t frequency = pdMS_TO_TICKS(frequency_ms);

    rhythm_state_t r_state = RHYTHM_BEAT;

    uint32_t interval_ms = start_interval_ms;
    if (interval_ms < 200) {
        interval_ms = 200;
    }
    uint32_t interval_ticks = interval_ms / frequency_ms;
    if (interval_ticks < 2) {
        interval_ticks = 2;
    }

    uint8_t current_beat = 1;
    uint16_t target_mask = (uint16_t)(1u << (esp_random() % 10));
    uint32_t ticks_in_phase = 0;
    uint32_t hits = 0;
    uint32_t early = 0; // нажатия мимо такта
    uint32_t late_miss = 0; // удары вообще без нажатия
    bool beat_hit = false;
    bool last_button_state_pressed = false;
    write_arcade_leds(target_mask);

    while (game_running_session(GAME_STATE_RHYTHM)) {
        uint16_t pressed_buttons = read_arcade_buttons();

        switch (r_state) {
            case RHYTHM_BEAT: {
                ticks_in_phase++;

                // Нажатие в окно удара: строго та кнопка, что горит
                if ((pressed_buttons > 0) && !last_button_state_pressed) {
                    last_button_state_pressed = true;
                    if (pressed_buttons == target_mask) {
                        if (!beat_hit) {
                            beat_hit = true;
                            hits++;
                            ESP_LOGI(TAG, "Beat %u hit!", current_beat);
                            // Подтверждение: гасим мишень сразу
                            write_arcade_leds(0x0000);
                        }
                    } else {
                        // Не та кнопка в окно удара — фальстарт
                        early++;
                        ESP_LOGI(TAG, "Wrong button on beat %u", current_beat);
                    }
                } else if (pressed_buttons == 0) {
                    last_button_state_pressed = false;
                }

                // Половина периода — окно удара, остальное — тишина.
                if (ticks_in_phase >= (interval_ticks + 1) / 2) {
                    write_arcade_leds(0);
                    if (!beat_hit) {
                        late_miss++;
                        ESP_LOGW(TAG, "Beat %u missed (no press)", current_beat);
                    }
                    // Ускорение: каждые 4 удара темп -10%, но не быстрее минимума
                    if ((current_beat % 4) == 0) {
                        uint32_t faster = (interval_ms * 9) / 10;
                        if (faster < min_interval_ms) {
                            faster = min_interval_ms;
                        }
                        interval_ms = faster;
                        interval_ticks = interval_ms / frequency_ms;
                        if (interval_ticks < 2) {
                            interval_ticks = 2;
                        }
                    }
                    ticks_in_phase = 0;
                    r_state = RHYTHM_PAUSE;
                }
                break;
            }

            case RHYTHM_PAUSE: {
                ticks_in_phase++;

                // Нажатие в паузе между ударами — фальстарт
                if ((pressed_buttons > 0) && !last_button_state_pressed) {
                    last_button_state_pressed = true;
                    early++;
                    ESP_LOGI(TAG, "Early press in pause (beat %u)", current_beat);
                } else if (pressed_buttons == 0) {
                    last_button_state_pressed = false;
                }

                // Половину интервала — тишина, затем следующий удар
                if (ticks_in_phase >= (interval_ticks / 2)) {
                    if (current_beat >= beats) {
                        r_state = RHYTHM_GAME_OVER;
                        break;
                    }
                    current_beat++;
                    ticks_in_phase = 0;
                    beat_hit = false;
                    // Мишень удара: случайная кнопка 0..9
                    int idx = esp_random() % 10;
                    target_mask = (uint16_t)(1u << idx);
                    write_arcade_leds(target_mask);
                    r_state = RHYTHM_BEAT;
                }
                break;
            }

            case RHYTHM_GAME_OVER: {
                ESP_LOGI(TAG, "=== GAME OVER ===");
                ESP_LOGI(TAG, "Hits: %lu / %u, early: %lu, missed: %lu",
                         (unsigned long)hits, beats,
                         (unsigned long)early, (unsigned long)late_miss);
                // Чистые попадания минус грязь, минимум 0
                int32_t clean = (int32_t)hits * 2 - (int32_t)early - (int32_t)late_miss;
                if (clean < 0) {
                    clean = 0;
                }
                score_session_hits((uint32_t)clean, (uint32_t)(beats * 2));

                write_arcade_leds(0x03FF);
                game_wait_ms(GAME_OVER_TIMEOUT_MS);
                last_wake_time = xTaskGetTickCount();

                write_arcade_leds(0x0000);
                game_complete_if_current();
                break;
            }
        }

        game_delay_until(&last_wake_time, frequency);
    }
}


// Главная задача диспетчер игр (работает на ядре 1)
void games_task(void *pvParameters) {
    (void)pvParameters; 
    ESP_LOGI(TAG, "Games task started on Core %d", xPortGetCoreID());
    led_strip_handle_t led_strip =onboard_led_init();
    ui_refresh_points_all();  //TODO вот тут надо обновить счет после загрузки его не видно, надо разок дернуть, было же так зачем удалил? 
    led_strip_set_pixel(led_strip, 0, 123, 123, 123);
    led_strip_refresh(led_strip);

    while (1) {
        game_state_t game;
        game_settings_t settings;
        int level;
        uint16_t idle_leds;
        portENTER_CRITICAL(&s_game_lock);
        game = s_requested_game;
        settings = s_requested_settings;
        level = s_requested_level;
        s_running_session = s_requested_session;
        idle_leds = s_idle_leds;
        portEXIT_CRITICAL(&s_game_lock);

        if (game == GAME_STATE_MENU) {
            UpdateLed(led_strip);
            write_arcade_leds(idle_leds);
            vTaskDelay(10);
            continue;
        }
        if (!game_session_is_current(s_running_session)) {
            continue;
        }
        score_session_begin(game, level, s_running_session);
        switch (game) {
            case GAME_STATE_NEIGHBOR_QUENCH:
                run_neighbor_quench_game(settings.rounds, settings.frequency_ms);
                break;
            case GAME_STATE_FLASH:
                run_flash_game(settings.rounds, settings.frequency_ms);
                break;
            case GAME_STATE_SIMON:
                run_simon_game(settings.rounds, settings.frequency_ms);
                break;
            case GAME_STATE_WHACK_MOLE:
                run_whack_mole_game(settings.game_duriation_sec, settings.frequency_ms);
                break;
            case GAME_STATE_CANDLE_SHOOT:
                run_candle_shoot_game(settings.difficulty_level1, settings.game_duriation_sec);
                break;
            case GAME_STATE_SECRET_CODE:
                run_secret_code_game(settings.difficulty_level1, settings.difficulty_level2, settings.game_duriation_sec, settings.frequency_ms);
                break;
            case GAME_STATE_TRAFFIC_LIGHT:
                run_traffic_light_game(settings.rounds, settings.difficulty_level1, settings.frequency_ms);
                break;
            case GAME_STATE_MIRROR:
                run_mirror_game(settings.rounds, settings.difficulty_level1, settings.frequency_ms);
                break;
            case GAME_STATE_ELECTRIC_CIRCUIT:
                run_electric_circuit_game(settings.difficulty_level1, settings.game_duriation_sec, settings.frequency_ms);
                break;
            case GAME_STATE_WAVE_CHASE:
                run_wave_chase_game(settings.rounds, 30, settings.difficulty_level1, settings.difficulty_level2);
                break;
            case GAME_STATE_PILOT_NAVIGATOR:
                run_pilot_navigator_game(settings.rounds, settings.difficulty_level1, settings.difficulty_level2, settings.frequency_ms);
                break;
            case GAME_STATE_RHYTHM:
                run_rhythm_game(settings.rounds, settings.difficulty_level1, settings.difficulty_level2, 10);
                break;
            default:
                game_complete_if_current();
                break;
        }
        // Старый сеанс завершился или был отменён; панель очищает её владелец.
        write_arcade_leds(0);
    }
}

static void UpdateLed(led_strip_handle_t led_strip ){
        
    static uint8_t red = 0;
    static uint8_t green = 85;
    static uint8_t blue = 170; // (исправим тип на uint8_t для простоты)

    // Увеличиваем каждый цвет с разной скоростью, чтобы они смешивались
    red += 1;
    green += 2;
    blue += 3;
    // Обновляем единственный светодиод на пине IO0
    led_strip_set_pixel(led_strip, 0, red, green, blue);
    led_strip_refresh(led_strip);

}
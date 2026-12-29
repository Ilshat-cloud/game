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
#define GAME_START_DELAY_MS 3000u // Ровно 3 с перед запуском игры (обратный отсчёт 3..2..1, старт сразу после скрытия 1)
#define WAVE_MIN_SPEED_MS 30u // Минимальный шаг волны, мс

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
static uint16_t s_last_btns = 0xFFFF;
static uint16_t s_last_leds = 0xFFFF;
static uint16_t s_last_hw_leds = 0xFFFF;

// Прототипы локальных функций (реализация ниже)
static led_strip_handle_t onboard_led_init(void);
static void run_neighbor_quench_game(uint8_t total_rounds, uint32_t frequency_ms, uint32_t reaction_ms);
static void run_flash_game(uint8_t rounds, uint32_t frequency_ms, uint32_t reaction_ms);
static void run_simon_game(uint8_t max_levels, uint32_t frequency_ms);
static void run_whack_mole_game(uint32_t duration_seconds, uint32_t frequency_ms, uint32_t reaction_ms);
static void run_candle_shoot_game(uint32_t burn_time_ms, uint32_t game_duration_sec);
static void run_secret_code_game(uint8_t code_length, uint8_t max_inputs_per_round, uint32_t game_duration_sec, uint32_t frequency_ms);
static void run_mirror_game(uint8_t rounds, uint32_t timeout_ms, uint32_t frequency_ms);
static void run_traffic_light_game(uint8_t rounds, uint32_t hit_timeout_ms, uint32_t frequency_ms);
static uint16_t apply_circuit_transformation(uint8_t btn_idx, uint16_t current_state);
static void run_electric_circuit_game(uint8_t target_count, uint32_t timeout_sec, uint32_t frequency_ms);
static uint16_t wave_mask_at(int8_t index, int8_t direction, uint8_t width);
static void run_wave_chase_game(uint8_t rounds, uint32_t initial_speed_ms, uint32_t min_speed_ms, uint8_t width);
static uint16_t generate_one_random_dot(uint8_t offset);
static uint16_t generate_two_random_dots(uint8_t offset);
static void run_pilot_navigator_game(uint8_t rounds, uint32_t pilot_interval_ms, uint32_t navigator_interval_ms, uint32_t frequency_ms);
static void run_rhythm_game(uint8_t beats, uint32_t start_interval_ms, uint32_t min_interval_ms, uint32_t frequency_ms);
static void UpdateLed(led_strip_handle_t led_strip);
static bool game_running_session(game_state_t expected);
static void game_complete_if_current(void);
static void game_wait_ms(uint32_t ms);
static void game_delay_until(TickType_t *last, TickType_t period);
static bool game_prepare_start(game_state_t game);

uint32_t game_request_start(game_state_t game, int level, const game_settings_t *settings) {
    uint32_t session = 0;
    if (game < GAME_STATE_NEIGHBOR_QUENCH || game > GAME_STATE_RHYTHM ||
        level < 1 || level > 10 || settings == NULL || settings->frequency_ms == 0 ||
        settings->reaction_ms < GAME_REACTION_FAST_MS || settings->reaction_ms > GAME_REACTION_SLOW_MS) {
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

static bool game_prepare_start(game_state_t game) {
    if (!game_running_session(game)) {
        return false;
    }
    write_arcade_leds(MCP_BTN_MASK_ALL);
    int64_t deadline_us = esp_timer_get_time() + (int64_t)GAME_START_DELAY_MS * 1000;
    uint8_t last_countdown = 0xFF;
    TickType_t last_wake_time = xTaskGetTickCount();
    TickType_t frequency = pdMS_TO_TICKS(GAME_BUTTON_POLL_MS);
    while (game_running_session(game)) {
        read_arcade_buttons();
        int64_t remaining_us = deadline_us - esp_timer_get_time();
        if (!game_running_session(game) || remaining_us <= 0) {
            break;
        }
        // Пороги строго по секундам: >2 с -> "3", >1 с -> "2", >0 с -> "1".
        uint8_t cd = 1;
        if (remaining_us > 2000000) {
            cd = 3;
        } else if (remaining_us > 1000000) {
            cd = 2;
        }
        if (cd != last_countdown) {
            last_countdown = cd;
            ui_mb_set_countdown(cd);
        }
        game_delay_until(&last_wake_time, frequency);
    }
    ui_mb_set_countdown(0);
    write_arcade_leds(0);
    // Даём LVGL (таймер 50 мс на ядре 0) скрыть "1" до запуска игры (с ограничением 150 мс).
    int64_t hide_wait_deadline_us = esp_timer_get_time() + 150000;
    while (game_running_session(game) && !ui_mb_is_countdown_hidden() && esp_timer_get_time() < hide_wait_deadline_us) {
        read_arcade_buttons();
        game_delay_until(&last_wake_time, frequency);
    }
    return game_running_session(game);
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
// Зеркало на экранные круги — через ящик (lv_* только в LVGL-контексте).
uint16_t read_arcade_buttons(void) {
    uint16_t b = mcp23s17_read_buttons();
    if (b != s_last_btns) {
        s_last_btns = b;
        ui_mb_mirror_btns(b);
    }
    return b;
}

// Вывод на 10 светодиодов через MCP23S17 (CS0): бит (n-1) = 1 — LED n горит.
// Зеркало на экранные круги — через ящик (lv_* только в LVGL-контексте).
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
// frequency_ms - период опроса кнопок (10 мс)
static void run_neighbor_quench_game(uint8_t total_rounds, uint32_t frequency_ms, uint32_t reaction_ms) {
    ESP_LOGI(TAG, "Starting Game 2: Neighbor Quench (Total rounds: %u, Freq: %lums)", total_rounds, (unsigned long)frequency_ms);

    TickType_t last_wake_time = xTaskGetTickCount();
    const TickType_t frequency = pdMS_TO_TICKS(frequency_ms);


    round_state_t r_state = ROUND_IDLE;
    uint16_t target_mask = 0; // Маска погасших кнопок, которые нужно нажать
    uint32_t tick_counter = 0;
    
    int64_t response_deadline_us = 0;
    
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
                    response_deadline_us = esp_timer_get_time() + (int64_t)reaction_ms * 1000;
                    r_state = ROUND_ACTIVE;
                    tick_counter = 0;
                }
                break;

            case ROUND_ACTIVE:
                if (esp_timer_get_time() > response_deadline_us) {
                    ESP_LOGI(TAG, "Timeout in round %u", current_round);
                    r_state = ROUND_IDLE;
                    tick_counter = 0;
                    break;
                }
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
static void run_flash_game(uint8_t rounds, uint32_t frequency_ms, uint32_t reaction_ms) {
    ESP_LOGI(TAG, "Starting Game 3: Flash (Rounds: %u, Tick: %lums)", rounds, (unsigned long)frequency_ms);

    TickType_t last_wake_time = xTaskGetTickCount();
    const TickType_t frequency = pdMS_TO_TICKS(frequency_ms);

    flash_state_t f_state = FLASH_SPAWN;
    uint16_t current_target_mask = 0;
    uint8_t current_round = 0;
    int lives = 3;
    
    uint32_t total_game_ms = 0;
    int64_t target_start_us = 0;
    uint32_t hits_done = 0;
    int last_idx = -1;
    uint16_t prev_buttons = read_arcade_buttons();

    while (game_running_session(GAME_STATE_FLASH)) {
        uint16_t pressed_buttons = read_arcade_buttons();
        uint16_t new_buttons = (uint16_t)(pressed_buttons & ~prev_buttons);
        prev_buttons = pressed_buttons;

        switch (f_state) {
            case FLASH_SPAWN: {
                if (current_round >= rounds || lives <= 0) {
                    f_state = FLASH_GAME_OVER;
                    break;
                }

                current_round++;

                // Выбираем 1 случайный светодиод из 10 (биты 0..9), не равный предыдущему
                int random_idx;
                do {
                    random_idx = (int)(esp_random() % 10);
                } while (random_idx == last_idx);
                last_idx = random_idx;
                current_target_mask = (uint16_t)(1u << random_idx);

                // Зажигаем только эту мишень и держим до нажатия или таймаута
                write_arcade_leds(current_target_mask);
                target_start_us = esp_timer_get_time();
                f_state = FLASH_WAIT_HIT;
                ESP_LOGI(TAG, "Target spawned on LED index: %d (Round %u/%u, Lives: %d)",
                         random_idx, current_round, rounds, lives);
                break;
            }

            case FLASH_WAIT_HIT: {
                int64_t elapsed_us = esp_timer_get_time() - target_start_us;
                uint32_t elapsed_ms = (uint32_t)(elapsed_us / 1000);
                // Держим мишень горящей всё окно ответа до попадания или таймаута.
                write_arcade_leds(current_target_mask);
                if (elapsed_us <= (int64_t)reaction_ms * 1000 &&
                    pressed_buttons == current_target_mask &&
                    new_buttons == current_target_mask) {
                    write_arcade_leds(0x0000);
                    total_game_ms += elapsed_ms;
                    hits_done++;
                    ESP_LOGI(TAG, "Hit! Reaction time: %lu ms", (unsigned long)elapsed_ms);
                    game_wait_ms(150);
                    last_wake_time = xTaskGetTickCount();
                    prev_buttons = read_arcade_buttons();
                    f_state = FLASH_SPAWN;
                } else if (elapsed_us >= (int64_t)reaction_ms * 1000) {
                    lives--;
                    write_arcade_leds(0x0000);
                    ESP_LOGW(TAG, "Target timed out after %lu ms (Lives left: %d)",
                             (unsigned long)reaction_ms, lives);
                    if (lives <= 0) {
                        f_state = FLASH_GAME_OVER;
                    } else {
                        game_wait_ms(150);
                        last_wake_time = xTaskGetTickCount();
                        prev_buttons = read_arcade_buttons();
                        f_state = FLASH_SPAWN;
                    }
                }
                break;
            }

            case FLASH_GAME_OVER: {
                // Скорость и полнота прохождения учитываются одинаково при
                // полном прохождении и при тайм-ауте.
                uint32_t avg_ms = hits_done ? (total_game_ms + hits_done / 2u) / hits_done : 0;
                score_session_flash(hits_done, rounds, avg_ms);
                ESP_LOGI(TAG, "Flash: %lu/%u, average %lu ms, lives left %d",
                         (unsigned long)hits_done, rounds, (unsigned long)avg_ms, lives);
                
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
    if (max_levels > sizeof(sequence)) {
        max_levels = sizeof(sequence);
    }
    uint8_t current_level = 0;
    uint8_t completed_levels = 0;
    uint8_t input_index = 0;

    int tick_counter = 0;
    int step_display_index = 0;
    
    // Таймаут 10 секунд на ввод игрока (переведенный в тики)
    const uint32_t safe_freq_ms = frequency_ms > 0 ? frequency_ms : 1;
    const int led_on_ticks = (int)((1000u + safe_freq_ms - 1u) / safe_freq_ms);
    const int step_ticks = (int)((1500u + safe_freq_ms - 1u) / safe_freq_ms);
    const uint32_t input_timeout_ticks = 10000u / safe_freq_ms;
    uint32_t input_idle_ticks = 0;

    bool last_button_state_pressed = false;

    // Небольшая пауза после стартовой засветки game_prepare_start (3 с),
    // чтобы первый шаг последовательности сразу был различим.
    write_arcade_leds(0x0000);
    game_wait_ms(300);
    last_wake_time = xTaskGetTickCount();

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
                ESP_LOGI(TAG, "Level %u generated (new step idx=%u)", current_level, sequence[current_level - 1]);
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
                else if (tick_counter == led_on_ticks) {
                    // Гасим светодиоды между шагами
                    write_arcade_leds(0x0000);
                } 
                else if (tick_counter >= step_ticks) {
                    tick_counter = 0;
                    step_display_index++;
                    
                    if (step_display_index >= effective_steps) {
                        // Показ завершен: один раз моргаем всем табло как сигнал к вводу
                        write_arcade_leds(0x03FF);
                        game_wait_ms(250);
                        write_arcade_leds(0x0000);
                        game_wait_ms(200);
                        last_wake_time = xTaskGetTickCount();

                        input_index = 0;
                        input_idle_ticks = 0;
                        last_button_state_pressed = (read_arcade_buttons() != 0);
                        s_state = SIMON_WAIT_INPUT;
                        ESP_LOGI(TAG, "Your turn! Enter sequence (%d steps).", effective_steps);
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
                    int effective_len = (current_level > 10) ? 10 : current_level;
                    int expected_led = sequence[window_start + input_index];

                    if (pressed_idx == expected_led) {
                        // Верно! Подсвечиваем нажатый диод в подтверждение
                        write_arcade_leds(1 << pressed_idx);
                        input_index++;
                        ESP_LOGI(TAG, "Correct step %u/%d (btn=%d)", input_index, effective_len, pressed_idx);

                        // Если игрок ввел всю текущую последовательность
                        if (input_index >= effective_len) {
                            completed_levels++;
                            game_wait_ms(300);
                            last_wake_time = xTaskGetTickCount(); // Пауза успеха
                            write_arcade_leds(0x0000);
                            if (current_level >= max_levels) {
                                s_state = SIMON_GAME_OVER;
                            } else {
                                s_state = SIMON_NEXT_LEVEL;
                            }
                        }
                    } else {
                        // Ошибка в последовательности!
                        ESP_LOGI(TAG, "Wrong button at step %u/%d! Expected %d, got %d",
                                 input_index + 1, effective_len, expected_led, pressed_idx);
                        s_state = SIMON_GAME_OVER;
                    }
                } 
                else if (pressed_buttons == 0) {
                    last_button_state_pressed = false;
                    write_arcade_leds(0x0000); // Гасим подтверждение
                }
                break;

            case SIMON_NEXT_LEVEL:
                // Между последовательностями всё табло горит, затем короткая пауза перед показом новой
                write_arcade_leds(0x03FF);
                game_wait_ms(1000);
                write_arcade_leds(0x0000);
                game_wait_ms(300);
                last_wake_time = xTaskGetTickCount();
                s_state = SIMON_ADD_STEP;
                break;

            case SIMON_GAME_OVER:
                ESP_LOGI(TAG, "=== GAME OVER ===");
                ESP_LOGI(TAG, "Reached Level: %u / %u", current_level, max_levels);
                score_session_hits((uint32_t)completed_levels, (uint32_t)max_levels);

                if (completed_levels >= max_levels) {
                    // Победа: всё табло ровно горит
                    write_arcade_leds(0x03FF);
                    game_wait_ms(GAME_OVER_TIMEOUT_MS);
                } else {
                    // Проигрыш: всё табло мигает 3 раза
                    for (int b = 0; b < 3 && game_running_session(GAME_STATE_SIMON); b++) {
                        write_arcade_leds(0x03FF);
                        game_wait_ms(250);
                        write_arcade_leds(0x0000);
                        game_wait_ms(250);
                    }
                    game_wait_ms(500);
                }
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
static void run_whack_mole_game(uint32_t duration_seconds, uint32_t frequency_ms, uint32_t reaction_ms) {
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
    int last_mole_idx = -1;
    uint32_t score = 0;
    uint32_t completed_targets = 0;
    int64_t game_deadline_us = esp_timer_get_time() + (int64_t)duration_seconds * 1000000;
    int64_t target_deadline_us = 0;

    bool last_button_state_pressed = false;

    while (game_running_session(GAME_STATE_WHACK_MOLE)) {
        uint16_t pressed_buttons = read_arcade_buttons();

        if (esp_timer_get_time() >= game_deadline_us) {
            if (m_state == MOLE_WAIT_HIT) {
                completed_targets++; // Незавершённая мишень тоже считается пропуском.
            }
            m_state = MOLE_GAME_OVER;
        }

        switch (m_state) {
            case MOLE_SPAWN: {
                // Выбираем нового случайного крота (0..9), не равного предыдущему
                int mole_idx;
                do {
                    mole_idx = (int)(esp_random() % 10);
                } while (mole_idx == last_mole_idx);
                last_mole_idx = mole_idx;
                current_mole_mask = (uint16_t)(1u << mole_idx);

                // Зажигаем светодиод-крота
                write_arcade_leds(current_mole_mask);
                target_deadline_us = esp_timer_get_time() + (int64_t)reaction_ms * 1000;
                m_state = MOLE_WAIT_HIT;
                // ESP_LOGI(TAG, "Mole spawned at LED: %d", mole_idx);
                break;
            }

            case MOLE_WAIT_HIT:
                if (esp_timer_get_time() > target_deadline_us) {
                    completed_targets++;
                    write_arcade_leds(0);
                    m_state = MOLE_SPAWN;
                    break;
                }
                // Проверяем нажатия по фронту (чтобы нельзя было просто зажать кнопку)
                if (pressed_buttons > 0 && !last_button_state_pressed) {
                    last_button_state_pressed = true;

                    // Если нажали ровно на того крота, который горит
                    if (pressed_buttons == current_mole_mask) {
                        score++;
                        completed_targets++;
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
                score_session_hits(score, completed_targets);
                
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
    int64_t last_update_us = esp_timer_get_time();
    int64_t fade_start_us = -1;

    // Таймер случайного появления новой затухающей свечи (от 1 до 2100 мс)
    uint32_t next_spawn_target_ms = 100 + (esp_random() % 2000);
    uint32_t spawn_timer_ms = 0;

    int active_fading_candle = -1; // Какая свеча сейчас мигает (-1 если нет)
    uint32_t pwm_counter = 0;

    bool last_button_state_pressed = false;

    while (game_running_session(GAME_STATE_CANDLE_SHOOT)) {
        uint16_t pressed_buttons = read_arcade_buttons();

        int64_t now_us = esp_timer_get_time();
        uint32_t delta_ms = (uint32_t)((now_us - last_update_us) / 1000);
        last_update_us += (int64_t)delta_ms * 1000;
        game_timer_ms += delta_ms;
        spawn_timer_ms += delta_ms;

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
                fade_start_us = -1;
                active_fading_candle = chosen;
                ESP_LOGI(TAG, "Candle #%d is dying! Save it!", chosen);
            }
        }

        // 3. Обработка сгорания активной свечи
        if (active_fading_candle != -1 && fade_start_us >= 0) {
            candles[active_fading_candle].fade_timer = (uint32_t)((now_us - fade_start_us) / 1000);

            // Момент начала — первое видимое погасание свечи.
            if (now_us - fade_start_us > (int64_t)burn_time_ms * 1000) {
                ESP_LOGW(TAG, "Candle #%d burned out completely! (-1 life)", active_fading_candle);
                candles[active_fading_candle].alive = false;
                candles[active_fading_candle].fading = false;
                active_fading_candle = -1;
                fade_start_us = -1;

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
                    if (i == active_fading_candle && fade_start_us >= 0) {
                        ESP_LOGI(TAG, "Candle #%d saved!", i);
                        candles[i].fading = false;
                        candles[i].fade_timer = 0;
                        active_fading_candle = -1;
                        fade_start_us = -1;
                    }
                }
            }
        } 
        else if (pressed_buttons == 0) {
            last_button_state_pressed = false;
        }

        // 5. Формирование маски светодиодов и Программный ШИМ для мигания
        pwm_counter = (uint32_t)((esp_timer_get_time() / 1000) % 100);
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
                    if (candles[i].fade_timer >= 20 && pwm_counter < (uint32_t)threshold) {
                        current_led_mask |= (1 << i);
                    }
                } else {
                    // Обычная живая свеча горит на 100% яркости
                    current_led_mask |= (1 << i);
                }
            }
        }

        write_arcade_leds(current_led_mask);
        if (active_fading_candle != -1 && fade_start_us < 0) {
            fade_start_us = esp_timer_get_time();
        }

        game_delay_until(&last_wake_time, frequency);
    }
}

// Реализация Игры 7: «Тайный код» (Mastermind)
// code_length - длина секретного кода (1-7)
// max_inputs_per_round - сколько кнопок игрок может нажать за одну попытку
// game_duration_sec - общее время игры в секундах (например, 60)
// frequency_ms - частота опроса (например, 50 мс)
#define SECRET_HINT_HOLD_US 1000000LL // Удержание >= 1 с: режим подсказки и сброс последовательности
#define SECRET_BLINK_US     100000LL  // Мигание (100 мс вкл / 100 мс выкл), заметное даже при коротком нажатии

static void run_secret_code_game(uint8_t code_length, uint8_t max_inputs_per_round, uint32_t game_duration_sec, uint32_t frequency_ms) {
    (void)max_inputs_per_round;
    ESP_LOGI(TAG, "Starting Game 7: Secret Code (Length: %u, Duration: %lus)",
             code_length, (unsigned long)game_duration_sec);

    TickType_t last_wake_time = xTaskGetTickCount();
    const TickType_t frequency = pdMS_TO_TICKS(frequency_ms);
    const TickType_t start_time = pdTICKS_TO_MS(xTaskGetTickCount()); // Время старта игры в миллисекундах   
    typedef enum {
        CODE_GENERATE_NEW,
        CODE_WAIT_INPUT,
        CODE_HOLDING,
        CODE_WIN,
        CODE_GAME_OVER
    } code_state_t;

    typedef enum {
        HINT_NONE = 0,      // Кнопки нет в коде — не горит
        HINT_MISPLACED = 1, // Кнопка есть в коде, но не на этом месте — мигает
        HINT_EXACT = 2      // Кнопка на своём месте — горит постоянно
    } secret_hint_t;

    code_state_t c_state = CODE_GENERATE_NEW;
    if (code_length < 1) {
        code_length = 1;
    }
    if (code_length > 7) {
        code_length = 7;
    }

    uint8_t secret_code[10] = {0};   // Уникальные кнопки кода (0..9)
    uint8_t player_input[10] = {0};  // Текущая вводимая последовательность
    uint8_t input_count = 0;

    int64_t game_deadline_us = esp_timer_get_time() + (int64_t)game_duration_sec * 1000000LL;
    int64_t press_start_us = 0;
    int64_t blink_toggle_us = 0;

    uint16_t prev_buttons = read_arcade_buttons();
    uint8_t held_btn = 0;
    secret_hint_t held_hint = HINT_NONE;
    bool is_hint_hold = false;
    bool blink_on = true;
    static uint8_t missed_blink_counter = 0;

    while (game_running_session(GAME_STATE_SECRET_CODE)) {
        uint16_t pressed_buttons = read_arcade_buttons();
        uint16_t new_buttons = (uint16_t)(pressed_buttons & ~prev_buttons);
        prev_buttons = pressed_buttons;
        int64_t now_us = esp_timer_get_time();

        // Общий таймер игры
        if (now_us >= game_deadline_us) {
            ESP_LOGI(TAG, "=== GAME OVER (TIMEOUT) ===");
            c_state = CODE_GAME_OVER;
        }

        switch (c_state) {
            case CODE_GENERATE_NEW: {
                // Генерируем случайную последовательность из уникальных кнопок 0..9
                bool used[10] = {false};
                for (int i = 0; i < code_length; i++) {
                    int val;
                    do {
                        val = esp_random() % 10;
                    } while (used[val]);        // Проверяем, что кнопка ещё не использовалась
                    used[val] = true;
                    secret_code[i] = (uint8_t)val;
                }

                ESP_LOGI(TAG, "New secret code generated! (Length: %u)", code_length);
                for (int i = 0; i < code_length; i++) {
                    ESP_LOGI(TAG, "  Secret[%d] = %u", i, secret_code[i]);
                }

                input_count = 0;
                for (int i = 0; i < code_length; i++) {
                    player_input[i] = 255;
                }
                prev_buttons = read_arcade_buttons();
                write_arcade_leds(0x0000);
                c_state = CODE_WAIT_INPUT;
                break;
            }

            case CODE_WAIT_INPUT: {
                if (new_buttons != 0) {
                    int idx = -1;
                    for (int i = 0; i < 10; i++) {
                        if (new_buttons & (1u << i)) {
                            idx = i;
                            break;
                        }
                    }
                    if (idx >= 0) {
                        held_btn = (uint8_t)idx;
                        press_start_us = now_us;
                        is_hint_hold = false;
                        blink_on = true;
                        blink_toggle_us = now_us + SECRET_BLINK_US;

                        // Мгновенно проверяем нажатую кнопку для текущей позиции
                        if (held_btn == secret_code[input_count]) {
                            held_hint = HINT_EXACT;
                        } else {
                            held_hint = HINT_NONE;
                            for (int i = 0; i < code_length; i++) {
                                if (secret_code[i] == held_btn) {
                                    held_hint = HINT_MISPLACED;
                                    missed_blink_counter=i;
                                    break;
                                }
                            }
                        }

                        if (held_hint == HINT_EXACT || held_hint == HINT_MISPLACED) {
                            write_arcade_leds((uint16_t)(1u << held_btn));
                        } else {
                            write_arcade_leds(0x0000);
                        }
                        ESP_LOGI(TAG, "Btn %u pressed at slot %u: %s",
                                 (unsigned)held_btn, (unsigned)input_count,
                                 held_hint == HINT_EXACT ? "EXACT (solid)" :
                                 held_hint == HINT_MISPLACED ? "IN CODE (blink)" : "NOT IN CODE (off)");
                        c_state = CODE_HOLDING;
                    }
                }
                break;
            }

            case CODE_HOLDING: {
                bool still_held = (pressed_buttons & (1u << held_btn)) != 0;
                static uint8_t blink_counter = 0;
                if (still_held) {
                    // Удержание >= 1 с — режим подсказки, текущая последовательность сбрасывается
                    if (!is_hint_hold && (now_us - press_start_us) >= SECRET_HINT_HOLD_US) {
                        is_hint_hold = true;
                        input_count = 0;
                        for (int i = 0; i < code_length; i++) {
                            player_input[i] = 255;
                        }
                    }

                    // Пока держим: точное попадание горит ровно, не на своём месте — мигает, чужая — не горит
                    if (held_hint == HINT_EXACT) {
                        write_arcade_leds((uint16_t)(1u << held_btn));
                    } else if (held_hint == HINT_MISPLACED) {
                        
                        if ((now_us >= blink_toggle_us)&&(blink_counter <(missed_blink_counter*2))) {      // Ошраничение мигнаий в зависсимости от метса кнопки в коде, чтобы знать какой он по счету в коде
                            blink_counter++;
                            blink_toggle_us += SECRET_BLINK_US;
                            if (blink_toggle_us <= now_us) {
                                blink_toggle_us = now_us + SECRET_BLINK_US;
                            }
                            blink_on = !blink_on;
                        }
                        write_arcade_leds(blink_on ? (uint16_t)(1u << held_btn) : 0x0000);
                    } else {
                        blink_counter=0;
                        write_arcade_leds(0x0000);
                    }
                    break;
                }

                // Кнопку отпустили — сразу гасим светодиод
                write_arcade_leds(0x0000);

                if (is_hint_hold) {
                    // Было удержание >= 1 с (подсказка): последовательность уже сброшена
                    c_state = CODE_WAIT_INPUT;
                    break;
                }

                // Короткое нажатие (< 1 с): засчитываем шаг в проверку последовательности
                bool duplicate = false;
                for (int i = 0; i < input_count; i++) {
                    if (player_input[i] == held_btn) {
                        duplicate = true;
                        break;
                    }
                }
                if (duplicate) {
                    ESP_LOGI(TAG, "Duplicate btn %u ignored", (unsigned)held_btn);
                    c_state = CODE_WAIT_INPUT;
                    break;
                }

                player_input[input_count++] = held_btn;
                ESP_LOGI(TAG, "Sequence input: btn %u (%u/%u)",
                         (unsigned)held_btn, (unsigned)input_count, (unsigned)code_length);

                if (input_count >= code_length) {
                    bool matched = true;
                    for (int i = 0; i < code_length; i++) {
                        if (player_input[i] != secret_code[i]) {
                            matched = false;
                            break;
                        }
                    }
                    if (matched) {
                        c_state = CODE_WIN;
                    } else {
                        ESP_LOGI(TAG, "Sequence mismatch! Resetting.");
                        uint16_t err_mask = 0;
                        for (int i = 0; i < code_length; i++) {
                            err_mask |= (uint16_t)(1u << player_input[i]);
                        }
                        for (int k = 0; k < 2 && game_running_session(GAME_STATE_SECRET_CODE); k++) {
                            write_arcade_leds(err_mask);
                            game_wait_ms(100);
                            write_arcade_leds(0x0000);
                            game_wait_ms(100);
                        }
                        last_wake_time = xTaskGetTickCount();
                        input_count = 0;
                        for (int i = 0; i < code_length; i++) {
                            player_input[i] = 255;
                        }
                        prev_buttons = read_arcade_buttons();
                        c_state = CODE_WAIT_INPUT;
                    }
                } else {
                    c_state = CODE_WAIT_INPUT;
                }
                break;
            }

            case CODE_WIN:
                // Успешный подбор — короткая вспышка всех LED и генерация нового кода
                write_arcade_leds(0x03FF);
                game_wait_ms(500);
                last_wake_time = xTaskGetTickCount();
                c_state = CODE_GAME_OVER; 
                break;

            case CODE_GAME_OVER:
                
                uint32_t elapsed_s = game_duration_sec-(uint32_t)((pdTICKS_TO_MS(xTaskGetTickCount()) - start_time)/1000);    //сколько осталось времени до конца игры
                score_session_hits(elapsed_s, game_duration_sec); // Чем меньше времени потрачено на подбор, тем выше результат
                ESP_LOGI(TAG, "=== GAME OVER === (cracked: %lu)", elapsed_s);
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
// timeout_ms - окно ожидания ответа на раунд в миллисекундах
// frequency_ms - период опроса кнопок (10 мс)
static void run_mirror_game(uint8_t rounds, uint32_t timeout_ms, uint32_t frequency_ms) {
    ESP_LOGI(TAG, "Starting Game 8: Mirror Reflection (Rounds: %u, Timeout: %lu ms)", rounds, (unsigned long)timeout_ms);

    TickType_t last_wake_time = xTaskGetTickCount();
    const TickType_t frequency = pdMS_TO_TICKS(frequency_ms);


    mirror_state_t m_state = MIRROR_SPAWN;

    uint8_t current_round = 0;
    uint16_t target_display_mask = 0;  // Что горит на экране
    uint16_t target_expected_mask = 0; // Что должен нажать игрок

    int64_t deadline_us = 0;
    uint16_t previous_buttons = read_arcade_buttons();
    uint32_t score = 0;

    // Зеркальные пары (индексы 0..9 для светодиодов 1..10):
    // 1<->7 (0<->6), 2<->6 (1<->5), 3<->8 (2<->7), 4<->10 (3<->9), 5<->9 (4<->8).
    static const uint8_t MIRROR_MAP[10] = {
        6, 5, 7, 9, 8,
        1, 0, 2, 4, 3
    };

    while (game_running_session(GAME_STATE_MIRROR)) {
        uint16_t pressed_buttons = read_arcade_buttons();
        uint16_t new_buttons = (uint16_t)(pressed_buttons & ~previous_buttons);
        previous_buttons = pressed_buttons;

        switch (m_state) {
            case MIRROR_SPAWN: {
                if (current_round >= rounds) {
                    m_state = MIRROR_GAME_OVER;
                    break;
                }

                current_round++;

                // Случайный светодиод (0..9) и его зеркальная пара по карте MIRROR_MAP.
                uint8_t source_idx = (uint8_t)(esp_random() % 10);
                uint8_t mirror_idx = MIRROR_MAP[source_idx];

                target_display_mask = (uint16_t)(1u << source_idx);
                target_expected_mask = (uint16_t)(1u << mirror_idx);

                // Зажигаем точку на панели
                write_arcade_leds(target_display_mask);
                deadline_us = esp_timer_get_time() + (int64_t)timeout_ms * 1000;
                m_state = MIRROR_WAIT_INPUT;
                
                ESP_LOGI(TAG, "Round %u/%u: LED %u -> mirror LED %u",
                         current_round, rounds, (unsigned)(source_idx + 1), (unsigned)(mirror_idx + 1));
                break;
            }

            case MIRROR_WAIT_INPUT: {
                int64_t now_us = esp_timer_get_time();
                if (now_us <= deadline_us && pressed_buttons == target_expected_mask &&
                    new_buttons == target_expected_mask) {
                    score++;
                    ESP_LOGI(TAG, "Correct! Score: %u", (unsigned)score);
                    write_arcade_leds(0x03FF);
                    game_wait_ms(150);
                    last_wake_time = xTaskGetTickCount();
                    m_state = MIRROR_SPAWN;
                } else if (now_us >= deadline_us) {
                    ESP_LOGW(TAG, "Round %u timeout!", current_round);
                    m_state = MIRROR_SPAWN;
                }
                break;
            }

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


// Реализация Игры 9: «Светофор» (Go/No-Go)
// rounds - количество раундов (цепочек мишеней)
// hit_timeout_ms - окно ожидания нажатия на мишень в миллисекундах
// frequency_ms - период опроса кнопок (10 мс)
static void run_traffic_light_game(uint8_t rounds, uint32_t hit_timeout_ms, uint32_t frequency_ms) {
    ESP_LOGI(TAG, "Starting Game 9: Traffic Light (Rounds: %u, Hit timeout: %lums)", rounds, (unsigned long)hit_timeout_ms);

    TickType_t last_wake_time = xTaskGetTickCount();
    const TickType_t frequency = pdMS_TO_TICKS(frequency_ms);


    tl_state_t tl_state = TL_NEW_CHAIN_SETUP;

    uint8_t current_round = 0;
    uint8_t current_chain_length = 0; // Рандомная длина от 3 до 8
    uint8_t current_step_in_chain = 0;
    uint8_t no_go_step = 0;           // Гарантированный шаг «красного света» в цепочке
    bool no_go_used = false;
    
    uint16_t current_target_mask = 0;
    
    int64_t target_deadline_us = 0;
    int64_t no_go_deadline_us = 0;
    
    uint32_t score = 0;
    uint32_t penalties = 0;
    bool failed_on_red = false;

    uint16_t previous_buttons = read_arcade_buttons();

    while (game_running_session(GAME_STATE_TRAFFIC_LIGHT)) {
        uint16_t pressed_buttons = read_arcade_buttons();
        uint16_t new_buttons = (uint16_t)(pressed_buttons & ~previous_buttons);
        previous_buttons = pressed_buttons;

        switch (tl_state) {
            case TL_NEW_CHAIN_SETUP: {
                if (current_round >= rounds) {
                    tl_state = TL_GAME_OVER;
                    break;
                }

                current_round++;
                current_step_in_chain = 0;
                no_go_used = false;
                
                // Рандомная длина цепочки от 3 до 8
                current_chain_length = 3 + (esp_random() % 6);
                // Гарантируем хотя бы 1 красный сигнал за цепочку (не на самом первом шаге)
                no_go_step = (uint8_t)(2 + (esp_random() % (current_chain_length - 1)));
                
                ESP_LOGI(TAG, "--- Round %u/%u: Chain length %u (red at step %u) ---",
                         current_round, rounds, current_chain_length, no_go_step);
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

                // Гарантированный красный сигнал на выбранном шаге + 20% шанс на остальных (кроме 1-го)
                if ((!no_go_used && current_step_in_chain == no_go_step) ||
                    (current_step_in_chain > 1 && (esp_random() % 100 < 20))) {
                    no_go_used = true;
                    current_target_mask = 0x03FF; // Все 10 светодиодов горят — «Красный свет»!
                    write_arcade_leds(current_target_mask);
                    // Фиксируем уже зажатые кнопки, чтобы ловить только передний фронт после старта красного света.
                    previous_buttons = pressed_buttons;
                    no_go_deadline_us = esp_timer_get_time() + 1500000;
                    tl_state = TL_NO_GO_SIGNAL;
                    ESP_LOGW(TAG, "NO-GO SIGNAL (ALL 10 LEDs)! Stop pressing!");
                    break;
                }

                // Выбираем случайный светодиод от 0 до 9 (обе панели «X»)
                int target_idx = esp_random() % 10;
                current_target_mask = (1 << target_idx);

                write_arcade_leds(current_target_mask);
                target_deadline_us = esp_timer_get_time() + (int64_t)hit_timeout_ms * 1000;
                tl_state = TL_GO_WAIT_HIT;
                break;
            }

            case TL_GO_WAIT_HIT: {
                int64_t now_us = esp_timer_get_time();
                if (now_us <= target_deadline_us && new_buttons != 0) {
                    if (pressed_buttons == current_target_mask && new_buttons == current_target_mask) {
                        score++;
                        write_arcade_leds(0x0000);
                        tl_state = TL_GO_SPAWN_TARGET;
                    } else {
                        penalties++;
                        ESP_LOGI(TAG, "Wrong button hit! Penalties: %u", (unsigned)penalties);
                    }
                }
                if (tl_state == TL_GO_WAIT_HIT && now_us >= target_deadline_us) {
                    ESP_LOGW(TAG, "Hit timeout! Missed target.");
                    penalties++;
                    tl_state = TL_GO_SPAWN_TARGET;
                }
                break;
            }

            case TL_NO_GO_SIGNAL: {
                // Режим «Стой / Не нажимай»: все 10 диодов горят ровно 1.5 секунды
                write_arcade_leds(0x03FF);

                // Передний фронт (0 -> 1) во время красного света = мгновенный проигрыш.
                // Кнопка, оставшаяся нажатой ещё до старта красного света, не штрафуется.
                if (new_buttons != 0) {
                    penalties++;
                    failed_on_red = true;
                    ESP_LOGW(TAG, "FOUL! Rising edge 0x%03X during NO-GO! Instant GAME OVER!", new_buttons);
                    tl_state = TL_GAME_OVER;
                    break;
                }

                // Длительность сигнала No-Go вышла (1500 мс)
                if (esp_timer_get_time() >= no_go_deadline_us) {
                    write_arcade_leds(0x0000);
                    game_wait_ms(200);
                    last_wake_time = xTaskGetTickCount();
                    previous_buttons = read_arcade_buttons();
                    tl_state = TL_GO_SPAWN_TARGET; // Возвращаемся к обычному режиму
                }
                break;
            }

            case TL_GAME_OVER: {
                ESP_LOGI(TAG, "=== GAME OVER ===");
                ESP_LOGI(TAG, "Successful hits: %u", (unsigned)score);
                ESP_LOGI(TAG, "Total penalties: %u", (unsigned)penalties);

                if (failed_on_red) {
                    ESP_LOGW(TAG, "Lost on RED LIGHT!");
                    score_session_hits(0, (score + penalties) > 0 ? (score + penalties) : 1);
                    for (int i = 0; i < 3 && game_running_session(GAME_STATE_TRAFFIC_LIGHT); i++) {
                        write_arcade_leds(0x0000);
                        game_wait_ms(120);
                        write_arcade_leds(0x03FF);
                        game_wait_ms(120);
                    }
                    if (GAME_OVER_TIMEOUT_MS > 720) {
                        game_wait_ms(GAME_OVER_TIMEOUT_MS - 720);
                    }
                } else {
                    score_session_hits(score, score + penalties);
                    write_arcade_leds(0x03FF);
                    game_wait_ms(GAME_OVER_TIMEOUT_MS);
                }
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

// Реализация Игры 10: «Электрическая цепь»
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
    uint32_t max_show_ticks = 5000 / frequency_ms; // 5 секунд показа паттерна

    uint32_t game_timer_ticks = 0;
    uint32_t max_game_ticks = (timeout_sec * 1000) / frequency_ms;

    bool last_button_state_pressed = false;
    uint32_t start_time = pdTICKS_TO_MS(xTaskGetTickCount()); // Время старта игры в миллисекундах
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

                ESP_LOGI(TAG, "Target pattern generated. Memorize it for 5 seconds!");
                write_arcade_leds(target_mask);

                show_timer_ticks = 0;
                player_mask = 0; // Игрок начинает с пустой панели
                c_state = CIRCUIT_PLAYING; // Переходим в фазу игры, но первые 5 сек показываем цель
                break;
            }

            case CIRCUIT_PLAYING: {
                show_timer_ticks++;
                game_timer_ticks++;

                // Первые 5 секунд держим подсказку (целевой паттерн) горящей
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

                score_session_hits(timeout_sec - (uint32_t)((pdTICKS_TO_MS(xTaskGetTickCount()) - start_time)/1000), timeout_sec); // Чем меньше времени потрачено на решение, тем выше результат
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

// Маска волны: голова и хвост на панели из десяти LED.
static uint16_t wave_mask_at(int8_t index, int8_t direction, uint8_t width) {
    uint16_t mask = 0;
    for (uint8_t i = 0; i < width; i++) {
        int pos = index - direction * i;
        if (pos >= 0 && pos < 10) {
            mask |= (uint16_t)(1u << pos);
        }
    }
    return mask;
}

// Игра 11: волна от одного края до другого и обратно.
// При отбитии волны (попадании по горящему LED) раунд сразу идёт дальше,
// скорость шага ускоряется от initial_speed_ms до min_speed_ms (30 мс),
// а сама волна разворачивается назад (или стартует с противоположного края).
static void run_wave_chase_game(uint8_t rounds, uint32_t initial_speed_ms,
                                uint32_t min_speed_ms, uint8_t width) {
    if (width < 1) {
        width = 1;
    }
    if (width > 3) {
        width = 3;
    }
    if (min_speed_ms < WAVE_MIN_SPEED_MS) {
        min_speed_ms = WAVE_MIN_SPEED_MS;
    }
    if (initial_speed_ms < min_speed_ms) {
        initial_speed_ms = min_speed_ms;
    }
    TickType_t last_wake_time = xTaskGetTickCount();
    const TickType_t frequency = pdMS_TO_TICKS(GAME_BUTTON_POLL_MS);
    uint32_t speed_ms = initial_speed_ms;
    int8_t index = 0;
    int8_t direction = 1;
    uint8_t completed_rounds = 0;
    uint32_t hits = 0;
    uint32_t misses = 0;
    bool pressed_before = (read_arcade_buttons() != 0);
    uint16_t mask = wave_mask_at(index, direction, width);
    write_arcade_leds(mask);
    int64_t deadline_us = esp_timer_get_time() + (int64_t)speed_ms * 1000;
    ESP_LOGI(TAG, "Starting Game 11: Wave Chase (Rounds: %u, Start: %lu ms, Min: %lu ms, Width: %u)",
             rounds, (unsigned long)initial_speed_ms, (unsigned long)min_speed_ms, width);

    while (game_running_session(GAME_STATE_WAVE_CHASE)) {
        uint16_t pressed = read_arcade_buttons();
        int64_t now_us = esp_timer_get_time();
        if (pressed == 0) {
            pressed_before = false;
        } else if (!pressed_before) {
            pressed_before = true;
            if (now_us <= deadline_us && (pressed & mask) != 0 && (pressed & ~mask) == 0) {
                hits++;
                completed_rounds++;
                if (completed_rounds >= rounds) {
                    ESP_LOGI(TAG, "Wave hit! Round %u/%u completed!", completed_rounds, rounds);
                    break;
                }
                if (rounds > 1 && initial_speed_ms > min_speed_ms) {
                    speed_ms = initial_speed_ms -
                        ((initial_speed_ms - min_speed_ms) * completed_rounds) / (rounds - 1);
                } else {
                    speed_ms = min_speed_ms;
                }
                int tail = (int)index - (int)direction * ((int)width - 1);
                if (tail < 0) {
                    tail = 0;
                }
                if (tail > 9) {
                    tail = 9;
                }
                if (direction == 1 && tail == 0) {
                    // Отбили у самого левого края — запускаем встречную волну справа
                    direction = -1;
                    index = 9;
                } else if (direction == -1 && tail == 9) {
                    // Отбили у самого правого края — запускаем встречную волну слева
                    direction = 1;
                    index = 0;
                } else {
                    direction = (int8_t)(-direction);
                    int next_idx = tail + (int)direction;
                    if (next_idx < 0) {
                        next_idx = 0;
                    }
                    if (next_idx > 9) {
                        next_idx = 9;
                    }
                    index = (int8_t)next_idx;
                }
                mask = wave_mask_at(index, direction, width);
                write_arcade_leds(mask);
                deadline_us = now_us + (int64_t)speed_ms * 1000;
                ESP_LOGI(TAG, "Wave deflected! Round %u/%u -> dir=%d, idx=%d, speed=%lu ms",
                         completed_rounds + 1, rounds, direction, index, (unsigned long)speed_ms);
            } else if (now_us <= deadline_us) {
                misses++;
            }
        }
        if (now_us >= deadline_us) {
            if (direction == 1 && index == 9) {
                direction = -1;
                index = 8;
            } else if (direction == -1 && index == 0) {
                // Волна прошла весь цикл без отбития — фиксируем промах и переходим к следующему раунду
                misses++;
                completed_rounds++;
                if (completed_rounds >= rounds) {
                    break;
                }
                write_arcade_leds(0x03FF);
                game_wait_ms(200);
                last_wake_time = xTaskGetTickCount();
                if (!game_running_session(GAME_STATE_WAVE_CHASE)) {
                    break;
                }
                if (rounds > 1 && initial_speed_ms > min_speed_ms) {
                    speed_ms = initial_speed_ms -
                        ((initial_speed_ms - min_speed_ms) * completed_rounds) / (rounds - 1);
                } else {
                    speed_ms = min_speed_ms;
                }
                index = 0;
                direction = 1;
                pressed_before = (read_arcade_buttons() != 0);
                ESP_LOGI(TAG, "Wave missed! Round %u/%u: speed=%lu ms",
                         completed_rounds + 1, rounds, (unsigned long)speed_ms);
            } else {
                index += direction;
            }
            mask = wave_mask_at(index, direction, width);
            write_arcade_leds(mask);
            deadline_us = esp_timer_get_time() + (int64_t)speed_ms * 1000;
        }
        game_delay_until(&last_wake_time, frequency);
    }
    if (game_running_session(GAME_STATE_WAVE_CHASE)) {
        ESP_LOGI(TAG, "Wave finished: hits=%lu, misses=%lu", (unsigned long)hits, (unsigned long)misses);
        score_session_hits(hits, hits + misses);
        write_arcade_leds(0x03FF);
        game_wait_ms(GAME_OVER_TIMEOUT_MS);
        write_arcade_leds(0);
        game_complete_if_current();
    }
}


// Генерация маски из 1 случайного диода в пределах заданного диапазона (offset: 0 или 5)
static uint16_t generate_one_random_dot(uint8_t offset) {
    uint8_t d = esp_random() % 5;
    return (uint16_t)(1u << (offset + d));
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

// Игра 12: пилот (левая зона 0..4) удерживает 1 горящую кнопку.
// Штурман (правая зона 5..9) меняется в 5 раз чаще; загораются 2 кнопки,
// нужно прожать их по одной (или вместе), пока паттерн не сменился.
static void run_pilot_navigator_game(uint8_t rounds, uint32_t pilot_interval_ms,
                                     uint32_t navigator_interval_ms, uint32_t frequency_ms) {
    ESP_LOGI(TAG, "Starting Game 12: Pilot & Navigator (Rounds: %u, Pilot: %lu ms, Nav: %lu ms)",
             rounds, (unsigned long)pilot_interval_ms, (unsigned long)navigator_interval_ms);
    TickType_t last_wake_time = xTaskGetTickCount();
    const TickType_t frequency = pdMS_TO_TICKS(frequency_ms);
    uint16_t pilot_target = generate_one_random_dot(0);
    uint16_t nav_pattern = generate_two_random_dots(5);
    uint16_t nav_remaining = nav_pattern;
    uint16_t last_pilot_sample = 0;
    uint16_t prev_right = read_arcade_buttons() & 0x03E0;
    uint32_t pilot_hits = 0;
    uint32_t pilot_attempts = 0;
    uint32_t nav_hits = 0;
    uint32_t nav_attempts = 0;

    write_arcade_leds(pilot_target | nav_remaining);
    int64_t shown_us = esp_timer_get_time();
    int64_t pilot_deadline_us = shown_us + (int64_t)pilot_interval_ms * 1000;
    int64_t nav_deadline_us = shown_us + (int64_t)navigator_interval_ms * 1000;
    while (game_running_session(GAME_STATE_PILOT_NAVIGATOR)) {
        uint16_t buttons = read_arcade_buttons();
        uint16_t right = buttons & 0x03E0;
        uint16_t nav_new = (uint16_t)(right & ~prev_right);
        prev_right = right;
        int64_t now_us = esp_timer_get_time();
        bool pilot_changed = false;
        bool nav_changed = false;
        bool leds_dirty = false;

        if (now_us <= nav_deadline_us && nav_new != 0) {
            uint16_t updated = (uint16_t)(nav_remaining & ~nav_new);
            if (updated != nav_remaining) {
                nav_remaining = updated;
                leds_dirty = true;
            }
            if (nav_remaining == 0) {
                nav_hits++;
                nav_attempts++;
                uint16_t next;
                do {
                    next = generate_two_random_dots(5);
                } while (next == nav_pattern);
                nav_pattern = next;
                nav_remaining = next;
                nav_changed = true;
                leds_dirty = true;
                ESP_LOGI(TAG, "Navigator cleared pattern! (%lu/%lu)",
                         (unsigned long)nav_hits, (unsigned long)nav_attempts);
            }
        }
        if (now_us >= nav_deadline_us) {
            nav_attempts++;
            uint16_t next;
            do {
                next = generate_two_random_dots(5);
            } while (next == nav_pattern);
            nav_pattern = next;
            nav_remaining = next;
            nav_changed = true;
            leds_dirty = true;
            ESP_LOGI(TAG, "Navigator timeout! (%lu/%lu)",
                     (unsigned long)nav_hits, (unsigned long)nav_attempts);
        }

        if (now_us <= pilot_deadline_us) {
            last_pilot_sample = buttons & 0x001F;
        }
        if (now_us >= pilot_deadline_us) {
            pilot_attempts++;
            if (last_pilot_sample == pilot_target) {
                pilot_hits++;
                ESP_LOGI(TAG, "Pilot round %lu/%u: HIT", (unsigned long)pilot_attempts, rounds);
            } else {
                ESP_LOGI(TAG, "Pilot round %lu/%u: MISS (expected=0x%02X, got=0x%02X)",
                         (unsigned long)pilot_attempts, rounds, pilot_target, last_pilot_sample);
            }
            if (pilot_attempts >= rounds) {
                break;
            }
            uint16_t next;
            do {
                next = generate_one_random_dot(0);
            } while (next == pilot_target);
            pilot_target = next;
            last_pilot_sample = 0;
            pilot_changed = true;
            leds_dirty = true;
        }
        if (leds_dirty) {
            write_arcade_leds(pilot_target | nav_remaining);
            now_us = esp_timer_get_time();
            if (pilot_changed) {
                pilot_deadline_us = now_us + (int64_t)pilot_interval_ms * 1000;
            }
            if (nav_changed) {
                nav_deadline_us = now_us + (int64_t)navigator_interval_ms * 1000;
            }
        }
        game_delay_until(&last_wake_time, frequency);
    }
    if (game_running_session(GAME_STATE_PILOT_NAVIGATOR)) {
        ESP_LOGI(TAG, "Pilot+Nav finished: pilot=%lu/%lu, nav=%lu/%lu",
                 (unsigned long)pilot_hits, (unsigned long)pilot_attempts,
                 (unsigned long)nav_hits, (unsigned long)nav_attempts);
        score_session_hits(pilot_hits + nav_hits, pilot_attempts + nav_attempts);
        write_arcade_leds(0x03FF);
        game_wait_ms(GAME_OVER_TIMEOUT_MS);
        write_arcade_leds(0);
        game_complete_if_current();
    }
}


// Игра 13: длительность окна удара задаётся уровнем, затем ускоряется.
// Пауза равна длительности окна; быстрее 250 мс окно не становится.
static void run_rhythm_game(uint8_t beats, uint32_t start_interval_ms,
                            uint32_t min_interval_ms, uint32_t frequency_ms) {
    TickType_t last_wake_time = xTaskGetTickCount();
    const TickType_t frequency = pdMS_TO_TICKS(frequency_ms);
    uint32_t window_ms = start_interval_ms / 2;
    uint32_t min_window_ms = min_interval_ms / 2;
    if (min_window_ms < GAME_REACTION_FAST_MS) {
        min_window_ms = GAME_REACTION_FAST_MS;
    }
    if (window_ms < min_window_ms) {
        window_ms = min_window_ms;
    }
    uint8_t current_beat = 1;
    uint32_t hits = 0, early = 0, late_miss = 0;
    bool beat_hit = false;
    rhythm_state_t state = RHYTHM_BEAT;
    uint16_t previous_buttons = read_arcade_buttons();
    uint16_t target = (uint16_t)(1u << (esp_random() % 10));
    write_arcade_leds(target);
    int64_t deadline_us = esp_timer_get_time() + (int64_t)window_ms * 1000;

    while (game_running_session(GAME_STATE_RHYTHM)) {
        uint16_t pressed = read_arcade_buttons();
        uint16_t new_buttons = (uint16_t)(pressed & ~previous_buttons);
        previous_buttons = pressed;
        int64_t now_us = esp_timer_get_time();
        if (state == RHYTHM_BEAT) {
            if (new_buttons != 0) {
                if (now_us <= deadline_us && !beat_hit && pressed == target && new_buttons == target) {
                    beat_hit = true;
                    hits++;
                    write_arcade_leds(0);
                } else {
                    early++;
                }
            }
            if (now_us >= deadline_us) {
                if (!beat_hit) {
                    late_miss++;
                }
                write_arcade_leds(0);
                deadline_us = esp_timer_get_time() + (int64_t)window_ms * 1000;
                state = RHYTHM_PAUSE;
            }
        } else if (state == RHYTHM_PAUSE) {
            if (new_buttons != 0) {
                early++;
            }
            if (now_us >= deadline_us) {
                if (current_beat >= beats) {
                    break;
                }
                if ((current_beat % 4) == 0) {
                    uint32_t faster = window_ms * 9u / 10u;
                    window_ms = faster < min_window_ms ? min_window_ms : faster;
                }
                current_beat++;
                beat_hit = false;
                target = (uint16_t)(1u << (esp_random() % 10));
                write_arcade_leds(target);
                deadline_us = esp_timer_get_time() + (int64_t)window_ms * 1000;
                state = RHYTHM_BEAT;
            }
        }
        game_delay_until(&last_wake_time, frequency);
    }
    if (game_running_session(GAME_STATE_RHYTHM)) {
        int32_t clean = (int32_t)hits * 2 - (int32_t)early - (int32_t)late_miss;
        if (clean < 0) {
            clean = 0;
        }
        score_session_hits((uint32_t)clean, (uint32_t)beats * 2u);
        write_arcade_leds(0x03FF);
        game_wait_ms(GAME_OVER_TIMEOUT_MS);
        write_arcade_leds(0);
        game_complete_if_current();
    }
}


// Главная задача диспетчер игр (работает на ядре 1)
void games_task(void *pvParameters) {
    (void)pvParameters; 
    ESP_LOGI(TAG, "Games task started on Core %d", xPortGetCoreID());
    led_strip_handle_t led_strip =onboard_led_init();

    led_strip_set_pixel(led_strip, 0, 0, 0, 0);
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
            //UpdateLed(led_strip);
            read_arcade_buttons(); // Кружки отражают кнопки и в режиме ожидания.
            write_arcade_leds(idle_leds);
            vTaskDelay(pdMS_TO_TICKS(10) ? pdMS_TO_TICKS(10) : 1);
            continue;
        }
        if (!game_session_is_current(s_running_session)) {
            continue;
        }
        // Подготовка относится к сессии, но не к таймерам и счёту игры.
        // Она общая для кнопок «Старт» и «Ещё раз» и прерывается «Стопом».
        if (!game_prepare_start(game)) {
            continue;
        }
        score_session_begin(game, level, s_running_session);
        switch (game) {
            case GAME_STATE_NEIGHBOR_QUENCH:
                run_neighbor_quench_game(settings.rounds, settings.frequency_ms, settings.reaction_ms);
                break;
            case GAME_STATE_FLASH:
                run_flash_game(settings.rounds, settings.frequency_ms, settings.reaction_ms);
                break;
            case GAME_STATE_SIMON:
                run_simon_game(settings.rounds, settings.frequency_ms);
                break;
            case GAME_STATE_WHACK_MOLE:
                run_whack_mole_game(settings.game_duriation_sec, settings.frequency_ms, settings.reaction_ms);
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
                run_wave_chase_game(settings.rounds, settings.difficulty_level1,
                                    WAVE_MIN_SPEED_MS, settings.difficulty_level2);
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
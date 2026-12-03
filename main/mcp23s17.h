#ifndef MCP23S17_H
#define MCP23S17_H

#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

// ---------- Пины общей SPI-шины (поменяй здесь, если переразведёшь) ----------
#ifndef MCP_SPI_MOSI
#define MCP_SPI_MOSI 11   // IO11-SD-MOSI
#endif
#ifndef MCP_SPI_MISO
#define MCP_SPI_MISO 13   // IO13-SD-MISO
#endif
#ifndef MCP_SPI_SCLK
#define MCP_SPI_SCLK 12   // IO12-SD-CLK
#endif
#ifndef MCP_SPI_HOST
#define MCP_SPI_HOST SPI2_HOST
#endif

// ---------- Chip Select ----------
#ifndef MCP_CS_BUTTONS
#define MCP_CS_BUTTONS 17 // IO17=CS1: кнопки led_btn 1..10
#endif
#ifndef MCP_CS_LEDS
#define MCP_CS_LEDS 10    // IO10=CS0: светодиоды led 1..10
#endif

#define MCP_SPI_HZ (5 * 1000 * 1000) // 5 мегабит

// Раскладка ног (адреса чипов = 0):
//   GPA0..GPA7 -> бит 0..7  (кнопка/светодиод 1..8)
//   GPB0       -> бит 8      (кнопка/светодиод 9)
//   GPB1       -> бит 9      (кнопка/светодиод 10)
#define MCP_BTN_MASK_ALL 0x03FFu

// Вызвать ОДИН раз до чтения/записи (идемпотентно).
// Настраивает: кнопки = входы + подтяжки к 3.3V, LED = выходы, всё погашено.
esp_err_t mcp23s17_init(void);

// Маска 10 кнопок: бит (n-1) = 1, если кнопка n НАЖАТА (железо даёт 0 при нажатии).
// Внутри антидребезг ~15 мс. Вызывать из games_task (не из ISR).
uint16_t mcp23s17_read_buttons(void);

// Маска 10 светодиодов: бит (n-1) = 1 — LED n горит (на ногу выдаём 3.3V).
void mcp23s17_write_leds(uint16_t mask);

#ifdef __cplusplus
}
#endif

#endif // MCP23S17_H

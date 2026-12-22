#include "mcp23s17.h"
#include "driver/spi_master.h"
#include "esp_log.h"

static const char *TAG = "mcp23s17";

// --- SPI opcodes (адреса чипов = 0) ---
#define MCP_OP_WRITE 0x40
#define MCP_OP_READ  0x41

// --- Регистры, BANK=0 ---
#define MCP_IODIRA  0x00
#define MCP_IODIRB  0x01
#define MCP_GPPUA   0x0C
#define MCP_GPPUB   0x0D
#define MCP_GPIOA   0x12
#define MCP_OLATA   0x14
#define MCP_OLATB   0x15
#define MCP_IOCON   0x0A

#define MCP_IOCON_VAL 0x08 // HAEN=1 (адресация вкл), BANK=0, SEQOP=0 (авто-инкремент вкл)

static spi_device_handle_t s_dev_btn = NULL;
static spi_device_handle_t s_dev_led = NULL;
static bool s_inited = false;
static bool s_owns_bus = false;
static unsigned s_read_errors = 0;

// Последнее удачное чтение (возвращаем при ошибке SPI, без фильтрации:
 // дребезг давят конденсаторы на кнопках, нужен максимум скорости)
static uint16_t s_last_ok = 0;

static esp_err_t mcp_write_reg(spi_device_handle_t dev, uint8_t reg, uint8_t val);
static esp_err_t mcp_read_regs(spi_device_handle_t dev, uint8_t reg, uint8_t *out, int n);

// Запись одного регистра
static esp_err_t mcp_write_reg(spi_device_handle_t dev, uint8_t reg, uint8_t val) {
    spi_transaction_t t = { 0 };
    t.length = 8 * 3;
    t.flags = SPI_TRANS_USE_TXDATA;
    t.tx_data[0] = MCP_OP_WRITE;
    t.tx_data[1] = reg;
    t.tx_data[2] = val;
    return spi_device_polling_transmit(dev, &t);
}

// Чтение N байт подряд начиная с reg (SEQOP=0, адрес авто-инкремент)
static esp_err_t mcp_read_regs(spi_device_handle_t dev, uint8_t reg, uint8_t *out, int n) {
    if ((n < 1) || (n > 2)) {
        return ESP_ERR_INVALID_ARG;
    }
    spi_transaction_t t = { 0 };
    t.length = 8 * (2 + n);
    t.flags = SPI_TRANS_USE_TXDATA | SPI_TRANS_USE_RXDATA;
    t.tx_data[0] = MCP_OP_READ;
    t.tx_data[1] = reg;
    t.tx_data[2] = 0x00;
    t.tx_data[3] = 0x00;
    esp_err_t r = spi_device_polling_transmit(dev, &t);
    if (r != ESP_OK) {
        return r;
    }
    for (int i = 0; i < n; i++) {
        out[i] = t.rx_data[2 + i];
    }
    return ESP_OK;
}

esp_err_t mcp23s17_init(void) {
    if (s_inited) {
        return ESP_OK;
    }

    spi_bus_config_t buscfg = {
        .mosi_io_num = MCP_SPI_MOSI,
        .miso_io_num = MCP_SPI_MISO,
        .sclk_io_num = MCP_SPI_SCLK,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = 8,
    };
    esp_err_t r = spi_bus_initialize(MCP_SPI_HOST, &buscfg, SPI_DMA_CH_AUTO);
    if (r == ESP_ERR_INVALID_STATE) {
        ESP_LOGW(TAG, "SPI bus already initialized (BSP?), reuse it");
    } else if (r != ESP_OK) {
        ESP_LOGE(TAG, "spi_bus_initialize failed: %s", esp_err_to_name(r));
        return r;
    } else {
        s_owns_bus = true;
    }

    spi_device_interface_config_t devcfg = {
        .clock_speed_hz = MCP_SPI_HZ,
        .mode = 0, // MCP23S17: mode 0,0
        .spics_io_num = MCP_CS_BUTTONS,
        .queue_size = 1,
    };
    r = spi_bus_add_device(MCP_SPI_HOST, &devcfg, &s_dev_btn);
    if (r != ESP_OK) {
        ESP_LOGE(TAG, "add buttons dev failed: %s", esp_err_to_name(r));
        if (s_owns_bus) {
            spi_bus_free(MCP_SPI_HOST);
            s_owns_bus = false;
        }
        return r;
    }
    devcfg.spics_io_num = MCP_CS_LEDS;
    r = spi_bus_add_device(MCP_SPI_HOST, &devcfg, &s_dev_led);
    if (r != ESP_OK) {
        ESP_LOGE(TAG, "add leds dev failed: %s", esp_err_to_name(r));
        spi_bus_remove_device(s_dev_btn);
        s_dev_btn = NULL;
        if (s_owns_bus) {
            spi_bus_free(MCP_SPI_HOST);
            s_owns_bus = false;
        }
        return r;
    }

    // При ошибке возвращаем её вызывающему; не перезагружаем приложение.
    const struct { spi_device_handle_t dev; uint8_t reg, val; } init_regs[] = {
        {s_dev_btn, MCP_IOCON, MCP_IOCON_VAL}, {s_dev_btn, MCP_IODIRA, 0xFF},
        {s_dev_btn, MCP_IODIRB, 0xFF}, {s_dev_btn, MCP_GPPUA, 0xFF},
        {s_dev_btn, MCP_GPPUB, 0xFF}, {s_dev_led, MCP_IOCON, MCP_IOCON_VAL},
        {s_dev_led, MCP_OLATA, 0}, {s_dev_led, MCP_OLATB, 0},
        {s_dev_led, MCP_IODIRA, 0}, {s_dev_led, MCP_IODIRB, 0},
    };
    for (unsigned i = 0; i < sizeof(init_regs) / sizeof(init_regs[0]); i++) {
        r = mcp_write_reg(init_regs[i].dev, init_regs[i].reg, init_regs[i].val);
        if (r != ESP_OK) {
            ESP_LOGE(TAG, "register init failed: %s", esp_err_to_name(r));
            spi_bus_remove_device(s_dev_led);
            spi_bus_remove_device(s_dev_btn);
            s_dev_led = NULL;
            s_dev_btn = NULL;
            if (s_owns_bus) {
                spi_bus_free(MCP_SPI_HOST);
                s_owns_bus = false;
            }
            return r;
        }
    }

    s_inited = true;
    ESP_LOGI(TAG, "two MCP23S17 ready: BTN cs=%d, LED cs=%d, %d Hz",
              MCP_CS_BUTTONS, MCP_CS_LEDS, MCP_SPI_HZ);
    return ESP_OK;
}

uint16_t mcp23s17_read_buttons(void) {
    uint8_t b[2] = { 0xFF, 0xFF };
    if (s_dev_btn == NULL) {
        return 0;
    }
    if (mcp_read_regs(s_dev_btn, MCP_GPIOA, b, 2) != ESP_OK) {
        if (++s_read_errors == 3) {
            ESP_LOGE(TAG, "button SPI read failed repeatedly; releasing buttons");
        }
        if (s_read_errors >= 3) {
            s_read_errors = 3;
            s_last_ok = 0;
        }
        return s_last_ok;
    }
    s_read_errors = 0;

    // Кнопка притянута к земле при нажатии => нажата = бит 0.
    // Без софтверного фильтра: дребезг давят конденсаторы, отдаём сырые данные сразу.
    s_last_ok = (uint16_t)(~( ((uint16_t)b[1] << 8) | b[0] )) & MCP_BTN_MASK_ALL;
    return s_last_ok;
}

esp_err_t mcp23s17_write_leds(uint16_t mask) {
    if (!s_inited || s_dev_led == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    mask &= MCP_BTN_MASK_ALL; // только 10 бит, GPB2..7 всегда 0
    spi_transaction_t t = { 0 };
    t.length = 8 * 4;
    t.flags = SPI_TRANS_USE_TXDATA;
    t.tx_data[0] = MCP_OP_WRITE;
    t.tx_data[1] = MCP_OLATA;
    t.tx_data[2] = (uint8_t)(mask & 0xFF);         // GPA0..7 -> LED 1..8
    t.tx_data[3] = (uint8_t)((mask >> 8) & 0xFF);  // GPB0,GPB1 -> LED 9,10
    esp_err_t r = spi_device_polling_transmit(s_dev_led, &t);
    if (r != ESP_OK) {
        ESP_LOGE(TAG, "led write failed: %s", esp_err_to_name(r));
    }
    return r;
}

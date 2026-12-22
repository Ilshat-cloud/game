
#include "esp_log.h"
#include "bsp/bsp_uedx80480043_wb_a.h"
#include "ui.h"
#include "games.h"
#include "score_storage.h"
#include "mcp23s17.h"
#include "ui_mailbox.h"
#include "ui_actions_ext.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "lvgl_port";

void app_main(void);

void app_main(void)
{
    ESP_LOGI(TAG, "display + LVGL via esp_lvgl_adapter  %dx%d", BSP_LCD_H_RES, BSP_LCD_V_RES);

    lv_display_t *disp = bsp_display_start();     //запускает на CORE 0 дисплей и LVGL, возвращает указатель на дисплей
    if (disp == NULL) {
        ESP_LOGE(TAG, "bsp_display_start failed");
        return;
    }

    score_storage_init(); // NVS: очки/звёзды/открытые уровни
    if (!bsp_display_lock(-1)) {
        ESP_LOGE(TAG, "Failed to lock LVGL");
        return;
    }
    ui_init();
    ui_refresh_points_all(); // NVS уже загружен; все обращения к LVGL под блокировкой BSP.
    ui_mb_init();
    bsp_display_unlock();

    // SPI-расширители: кнопки (CS1=IO17) + светодиоды (CS0=IO10), 5 МГц
    {
        esp_err_t mcp_ret = mcp23s17_init();
        if (mcp_ret != ESP_OK) {
            ESP_LOGE(TAG, "MCP23S17 init failed: %s (games run without hardware)",
                        esp_err_to_name(mcp_ret));
        }
    }



    ESP_LOGI(TAG, "LVGL widgets running, touch GT911 to interact");
    // Создаем задачу игр и привязываем её строго к ЯДРУ 1 (xCoreID = 1)
    // Параметры: задача, имя, размер стека, аргументы, приоритет, дескриптор, номер ядра
    BaseType_t ret = xTaskCreatePinnedToCore(games_task,"games_task", 4096, NULL,5,NULL,
        1 // <--- Ядро 1 (графика крутится на ядре 0 в адаптере LVGL)
    );

    if (ret != pdPASS) {
        ESP_LOGE(TAG, "Failed to create games_task!");
    }
}




#include "panel.h"

#include "driver/spi_master.h"
#include "esp_check.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_vendor.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "sdkconfig.h"

enum { LCD_SCK = 6, LCD_MOSI = 7, LCD_CS = 10, LCD_DC = 4, LCD_RST = 5 };
static const char *TAG = "panel";
static esp_lcd_panel_handle_t panel;
static SemaphoreHandle_t transfer_done;

static bool color_done(esp_lcd_panel_io_handle_t io, esp_lcd_panel_io_event_data_t *event, void *ctx)
{
    BaseType_t wake = pdFALSE;
    xSemaphoreGiveFromISR((SemaphoreHandle_t)ctx, &wake);
    return wake == pdTRUE;
}

esp_err_t panel_init(void)
{
    transfer_done = xSemaphoreCreateBinary();
    ESP_RETURN_ON_FALSE(transfer_done, ESP_ERR_NO_MEM, TAG, "DMA completion");
    const spi_bus_config_t bus = {
        .mosi_io_num = LCD_MOSI,
        .miso_io_num = -1,
        .sclk_io_num = LCD_SCK,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = LCD_WIDTH * LCD_STRIPE_ROWS * sizeof(uint16_t),
    };
    ESP_RETURN_ON_ERROR(spi_bus_initialize(SPI2_HOST, &bus, SPI_DMA_CH_AUTO), TAG, "SPI bus");

    esp_lcd_panel_io_handle_t io;
    const esp_lcd_panel_io_spi_config_t config = {
        .cs_gpio_num = LCD_CS,
        .dc_gpio_num = LCD_DC,
        .spi_mode = 0,
        .pclk_hz = CONFIG_TRACKER_LCD_CLOCK_MHZ * 1000000,
        .trans_queue_depth = 1,
        .lcd_cmd_bits = 8,
        .lcd_param_bits = 8,
    };
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_io_spi(SPI2_HOST, &config, &io), TAG, "SPI LCD IO");
    const esp_lcd_panel_io_callbacks_t callbacks = {.on_color_trans_done = color_done};
    ESP_RETURN_ON_ERROR(esp_lcd_panel_io_register_event_callbacks(io, &callbacks, transfer_done),
        TAG, "DMA callback");

    const esp_lcd_panel_dev_config_t device = {
        .reset_gpio_num = LCD_RST,
#ifdef CONFIG_TRACKER_LCD_BGR
        .rgb_ele_order = LCD_RGB_ELEMENT_ORDER_BGR,
#else
        .rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB,
#endif
        .data_endian = LCD_RGB_DATA_ENDIAN_BIG,
        .bits_per_pixel = 16,
    };
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_st7789(io, &device, &panel), TAG, "ST7789");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_reset(panel), TAG, "reset");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_init(panel), TAG, "init");
#ifdef CONFIG_TRACKER_LCD_INVERT
    ESP_RETURN_ON_ERROR(esp_lcd_panel_invert_color(panel, true), TAG, "inversion");
#else
    ESP_RETURN_ON_ERROR(esp_lcd_panel_invert_color(panel, false), TAG, "inversion");
#endif
    ESP_RETURN_ON_ERROR(esp_lcd_panel_swap_xy(panel, true), TAG, "landscape");
#ifdef CONFIG_TRACKER_LCD_ROTATE_180
    return esp_lcd_panel_mirror(panel, false, true);
#else
    return esp_lcd_panel_mirror(panel, true, false);
#endif
}

esp_err_t panel_write(int x, int y, int width, int rows, const uint16_t *pixels)
{
    ESP_RETURN_ON_ERROR(esp_lcd_panel_draw_bitmap(panel, x, y, x + width, y + rows, pixels),
        TAG, "write stripe");
    // The DMA engine owns the stripe until the completion interrupt.
    return xSemaphoreTake(transfer_done, pdMS_TO_TICKS(1000)) == pdTRUE ? ESP_OK : ESP_ERR_TIMEOUT;
}

esp_err_t panel_show(void)
{
    return esp_lcd_panel_disp_on_off(panel, true);
}

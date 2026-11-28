#pragma once

#include <stdint.h>
#include "esp_err.h"

enum { LCD_WIDTH = 320, LCD_HEIGHT = 240, LCD_STRIPE_ROWS = 8 };

esp_err_t panel_init(void);
esp_err_t panel_write(int x, int y, int width, int rows, const uint16_t *pixels);
esp_err_t panel_show(void);

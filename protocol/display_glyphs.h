#pragma once

#include <stdint.h>

enum { DISPLAY_GLYPH_WIDTH = 5, DISPLAY_GLYPH_HEIGHT = 7, DISPLAY_GLYPH_ADVANCE = 6 };

#ifdef __cplusplus
extern "C" {
#endif

const uint8_t *display_glyph(char ch);

#ifdef __cplusplus
}
#endif

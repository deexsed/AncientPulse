#include "icons.h"

extern const uint8_t atlas_start[] asm("_binary_dota_icons_bin_start");
extern const uint8_t atlas_end[] asm("_binary_dota_icons_bin_end");

bool icon_find(uint32_t key, icon_t *icon)
{
    return icon_atlas_find(atlas_start, (uintptr_t)atlas_end - (uintptr_t)atlas_start, key, icon);
}

#include "icon_atlas.h"

#include <string.h>

static uint32_t u32(const uint8_t *data)
{
    return (uint32_t)data[0] | (uint32_t)data[1] << 8 |
        (uint32_t)data[2] << 16 | (uint32_t)data[3] << 24;
}

bool icon_atlas_find(const uint8_t *atlas, size_t size, uint32_t key, icon_t *icon)
{
    if (!key || size < 8 || memcmp(atlas, "GSIA", 4) != 0) {
        return false;
    }
    const uint8_t *index = atlas + 8;
    size_t count = u32(atlas + 4);
    if (count > (size - 8) / 8) {
        return false;
    }
    size_t lo = 0, hi = count;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        if (u32(index + mid * 8) < key) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    if (lo == count || u32(index + lo * 8) != key) {
        return false;
    }
    size_t payload = 8 + count * 8;
    size_t offset = u32(index + lo * 8 + 4);
    if (offset > size - payload || size - payload - offset < 35) {
        return false;
    }
    const uint8_t *data = atlas + payload + offset;
    size_t needed = 35 + data[2] + ((unsigned)data[0] * data[1] + 1) / 2;
    if (!data[0] || !data[1] || needed > size - payload - offset) {
        return false;
    }
    *icon = (icon_t){data[0], data[1], data[2], data + 3, data + 35 + data[2],
        (const char *)data + 35};
    return true;
}

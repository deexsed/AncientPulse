#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint8_t width, height, title_length;
    const uint8_t *palette, *pixels;
    const char *title;
} icon_t;

static inline uint32_t icon_id(const char *key)
{
    if (!*key) {
        return 0;
    }
    uint32_t hash = UINT32_C(2166136261);
    for (; *key; ++key) {
        hash = (hash ^ (uint8_t)*key) * UINT32_C(16777619);
    }
    return hash;
}

#ifdef __cplusplus
extern "C" {
#endif

bool icon_atlas_find(const uint8_t *atlas, size_t size, uint32_t key, icon_t *icon);

#ifdef __cplusplus
}
#endif

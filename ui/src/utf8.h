#ifndef NOPENUI_UTF8_H
#define NOPENUI_UTF8_H
#include <stdint.h>

/* Return UINT32_MAX on invalid UTF-8 or end. Advance only on success. */
static inline uint32_t nui_utf8_next(const char *bytes, uint32_t length, uint32_t *cursor)
{
    uint32_t start = *cursor;
    if (start >= length)
        return UINT32_MAX;
    unsigned char first = (unsigned char)bytes[start];
    uint32_t value, count, minimum;
    if (first < 0x80) {
        value = first;
        count = 1;
        minimum = 0;
    } else if (first < 0xc2 || first > 0xf4) {
        return UINT32_MAX;
    } else if (first < 0xe0) {
        value = first & 0x1fu;
        count = 2;
        minimum = 0x80;
    } else if (first < 0xf0) {
        value = first & 0x0fu;
        count = 3;
        minimum = 0x800;
    } else {
        value = first & 0x07u;
        count = 4;
        minimum = 0x10000;
    }
    if (count > length - start)
        return UINT32_MAX;
    for (uint32_t offset = 1; offset < count; ++offset) {
        unsigned char next = (unsigned char)bytes[start + offset];
        if ((next & 0xc0u) != 0x80u)
            return UINT32_MAX;
        value = (value << 6) | (next & 0x3fu);
    }
    if (value < minimum || value > 0x10ffff || (value >= 0xd800 && value <= 0xdfff))
        return UINT32_MAX;
    *cursor = start + count;
    return value;
}

static inline uint32_t nui_utf8_previous(const char *bytes, uint32_t cursor)
{
    if (cursor)
        do { --cursor; } while (cursor && ((unsigned char)bytes[cursor] & 0xc0u) == 0x80u);
    return cursor;
}

static inline int nui_utf8_line(const char *bytes, uint32_t length)
{
    if (length && !bytes)
        return 0;
    uint32_t cursor = 0;
    while (cursor < length) {
        uint32_t scalar = nui_utf8_next(bytes, length, &cursor);
        if (scalar == UINT32_MAX || scalar < 0x20 || (scalar >= 0x7f && scalar <= 0x9f))
            return 0;
    }
    return 1;
}
#endif

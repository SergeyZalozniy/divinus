#include "g711.h"

/* After the public domain Sun Microsystems / CCITT reference (g711.c) */

int16_t g711_alaw_decode(uint8_t code) {
    int t, seg;

    code ^= 0x55;
    t = (code & 0x0F) << 4;
    seg = (code & 0x70) >> 4;
    switch (seg) {
        case 0: t += 8; break;
        case 1: t += 0x108; break;
        default: t += 0x108; t <<= seg - 1;
    }
    return (code & 0x80) ? t : -t;
}

int16_t g711_ulaw_decode(uint8_t code) {
    int t;

    code = ~code;
    t = ((code & 0x0F) << 3) + 0x84;
    t <<= (code & 0x70) >> 4;
    return (code & 0x80) ? (0x84 - t) : (t - 0x84);
}

static const int16_t segEnd[8] = {
    0xFF, 0x1FF, 0x3FF, 0x7FF, 0xFFF, 0x1FFF, 0x3FFF, 0x7FFF
};

static int segment(int value) {
    for (int i = 0; i < 8; i++)
        if (value <= segEnd[i]) return i;
    return 8;
}

uint8_t g711_alaw_encode(int16_t pcm) {
    int mask, seg, value = pcm;
    uint8_t aval;

    if (value >= 0) mask = 0xD5;
    else {
        mask = 0x55;
        value = -value - 8;
        if (value < 0) value = 0;
    }

    seg = segment(value);
    if (seg >= 8) return (uint8_t)(0x7F ^ mask);
    aval = seg << 4;
    if (seg < 2) aval |= (value >> 4) & 0x0F;
    else aval |= (value >> (seg + 3)) & 0x0F;
    return aval ^ mask;
}

uint8_t g711_ulaw_encode(int16_t pcm) {
    int mask, seg, value = pcm;
    uint8_t uval;

    if (value < 0) {
        value = 0x84 - value;
        mask = 0x7F;
    } else {
        value += 0x84;
        mask = 0xFF;
    }
    if (value > 0x7FFF) value = 0x7FFF;

    seg = segment(value);
    if (seg >= 8) return (uint8_t)(0x7F ^ mask);
    uval = (seg << 4) | ((value >> (seg + 3)) & 0x0F);
    return uval ^ mask;
}

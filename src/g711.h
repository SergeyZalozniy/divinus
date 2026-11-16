#pragma once

#include <stdint.h>

/* ITU-T G.711 A-law and mu-law, 8-bit codes <-> 16-bit linear PCM.
   Decoding is exact (the codes expand to the 13/14-bit linear values
   scaled to 16 bits, as in the ITU reference and the Sun/CCITT code). */

int16_t g711_alaw_decode(uint8_t code);
int16_t g711_ulaw_decode(uint8_t code);
uint8_t g711_alaw_encode(int16_t pcm);
uint8_t g711_ulaw_encode(int16_t pcm);

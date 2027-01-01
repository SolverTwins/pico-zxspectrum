/* TAP and TZX tapes, played as the pulses the EAR socket hears */
#ifndef ZX_TAPE_H
#define ZX_TAPE_H
#include <stdint.h>
typedef struct
{
    uint32_t size;
    uint8_t tzx, is48;
    /* where it is: all that a saved state needs */
    uint32_t pos;      /* the next block */
    uint8_t phase;     /* of the block being played */
    uint8_t level, playing, last, bit, ended;
    uint32_t data, left, pulses, plen;  /* bytes: where and how many; tones */
    uint16_t pilot, sync1, sync2, zero, one;
    uint32_t pause;    /* ms after the block */
    uint32_t loop, loops, callat, calls;
    uint32_t csw;      /* T of a CSW sample */
    uint32_t cur;      /* the block being played, for the display */
    uint32_t gp[8];    /* generalized data: see tape.c */
} tape_t;
enum { TAPE_KEEP = 1, TAPE_LOW = 2, TAPE_HIGH = 4, TAPE_STOP = 8, TAPE_END = 16 };
void tape_open(tape_t *t, const uint8_t *d, uint32_t size);
int tape_model(const uint8_t *d, uint32_t size); /* 48, 128, or 0: it does not say */
void tape_rewind(tape_t *t);
/* the T states until the next edge, and what happens then (flags) */
uint32_t tape_next(tape_t *t, const uint8_t *d, uint32_t tms, int *flags);
/* The next block as the ROM loads it, NULL if it is not of that kind; tape_skip() goes on after it */
const uint8_t *tape_rom(tape_t *t, const uint8_t *d, uint32_t *len, uint32_t *after);
#endif

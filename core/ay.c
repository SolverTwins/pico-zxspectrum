/* AY-3-8910 / YM2149. The step is the tone generators' clock, the input / 8
 * (each tone half period is `per` of them); noise and envelope as the chip. */
#include "ay.h"
#include <string.h>
#include "gr_port.h"

/* the DAC's 16 levels, measured on the chip by Matthew Westcott */
static const uint16_t GR_RAM_CONST vol[16] = {
    0, 41, 60, 86, 126, 184, 254, 414, 495, 795, 1119, 1428, 1888, 2391, 2945, 3600};

void ay_reset(ay_t *a)
{
    memset(a, 0, sizeof(*a));
    a->lfsr = 1;
    a->eper = 1;
    a->nper = 1;
    for (int c = 0; c < 3; c++)
        a->per[c] = 1;
    for (int r = 0; r < 16; r++)
        ay_write(a, r, 0);
}

void GR_HOT(ay_write)(ay_t *a, uint8_t r, uint8_t v)
{
    static const uint8_t GR_RAM_CONST mask[16] = {255, 15, 255, 15, 255, 15, 31, 255, 31, 31, 31, 255, 255, 15, 255, 255};
    r &= 15;
    v &= mask[r];
    a->reg[r] = v;
    if (r < 6)
    {
        const int c = r >> 1;
        const uint16_t p = a->reg[c * 2] | a->reg[c * 2 + 1] << 8;
        a->per[c] = p ? p : 1;
    }
    else if (r == 6)
        a->nper = v ? v : 1;
    else if (r == 11 || r == 12)
    {
        const uint32_t p = a->reg[11] | a->reg[12] << 8;
        a->eper = p ? p * 2 : 1;
    }
    else if (r == 13)
    {
        a->eatt = v & 4 ? 15 : 0;
        if (!(v & 8))
        { /* 0-7: once, then low */
            a->ehold = 1;
            a->ealt = a->eatt;
        }
        else
        {
            a->ehold = v & 1;
            a->ealt = v & 2 ? 15 : 0;
        }
        a->epos = 15;
        a->ecnt = 0;
        a->estop = 0;
    }
}

void GR_HOT(ay_run)(ay_t *a, int steps, int32_t sum[3])
{
    const uint32_t mix = a->reg[7];
    while (steps-- > 0)
    {
        if (++a->ncnt >= a->nper * 2)
        {
            a->ncnt = 0;
            a->lfsr = a->lfsr >> 1 | ((a->lfsr ^ a->lfsr >> 3) & 1) << 16;
        }
        const uint32_t noise = a->lfsr & 1;
        if (!a->estop && ++a->ecnt >= a->eper)
        {
            a->ecnt = 0;
            if (--a->epos < 0)
            {
                a->epos = 15;
                a->eatt ^= a->ealt;
                if (a->ehold)
                {
                    a->estop = 1;
                    a->epos = 0;
                }
            }
        }
        const uint32_t env = (uint32_t)a->epos ^ a->eatt;
        for (int c = 0; c < 3; c++)
        {
            if (++a->cnt[c] >= a->per[c])
            {
                a->cnt[c] = 0;
                a->out[c] ^= 1;
            }
            if ((a->out[c] | mix >> c) & (noise | mix >> (c + 3)) & 1)
            {
                const uint32_t v = a->reg[8 + c];
                sum[c] += vol[v & 16 ? env : v];
            }
        }
    }
}

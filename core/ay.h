/* AY-3-8910 / YM2149, played in steps of 8 clocks up to the moment of each write. */
#ifndef AY_H
#define AY_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct
{
    uint8_t reg[16], sel;
    uint16_t cnt[3], per[3];
    uint8_t out[3];
    uint8_t nper, ncnt, nout;
    uint32_t lfsr;
    uint32_t eper, ecnt;
    int8_t epos;
    uint8_t ehold, ealt, eatt, estop;
    uint32_t mask;            /* tone and noise off, per channel */
    int32_t dc[2];            /* the DC blocker */
} ay_t;
void ay_reset(ay_t *a);
void ay_write(ay_t *a, uint8_t reg, uint8_t v);
/* `steps` of 8 clocks; adds each channel's level (0..4095 a step) */
void ay_run(ay_t *a, int steps, int32_t sum[3]);
#ifdef __cplusplus
}
#endif
#endif

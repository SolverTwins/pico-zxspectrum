/* uPD765A with one drive and a DSK / EDSK image in memory */
#ifndef CPC_FDC_H
#define CPC_FDC_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct
{
    /* the disc: the image itself, written in place */
    uint8_t *img;
    uint32_t size;
    uint8_t tracks, sides, extended, dirty;
    uint32_t track[2][86]; /* offset of each track's block, 0: not formatted */
    /* the chip */
    uint8_t motor, phase, cmd[9], ncmd, want, res[7], nres, pres;
    uint8_t cyl[4], seekdone[4], st0, st1, st2, idpos;
    uint8_t *data;       /* the sector being transferred */
    uint32_t len, pos;   /* bytes of it */
    uint32_t have;       /* bytes there are in the image */
    uint8_t weak, writing, scan;
    uint8_t stop;        /* no sector follows this one */
    uint8_t secst1, secst2;
    uint8_t *id;         /* its entry in the track block */
    uint8_t fmt[4], fmtn;
    uint32_t last;       /* time of the last transfer, us */
    uint8_t led;
} fdc_t;
void fdc_reset(fdc_t *f);
int fdc_insert(fdc_t *f, uint8_t *img, uint32_t size); /* 0: not a DSK */
uint8_t fdc_status(fdc_t *f, uint32_t now);
uint8_t fdc_read(fdc_t *f, uint32_t now);
void fdc_write(fdc_t *f, uint32_t now, uint8_t v);
/* the sector with this number, for the directory */
const uint8_t *fdc_sector(fdc_t *f, int cyl, int side, int r, uint32_t *len);
/* the lowest sector number of a track, -1: none */
int fdc_first(fdc_t *f, int cyl);
#ifdef __cplusplus
}
#endif
#endif

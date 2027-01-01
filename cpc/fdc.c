/*
 * The CPC's disc controller, uPD765A, over a DSK or EDSK image. Transfers are
 * not timed byte by byte: the data is there when the CPU asks for it, and a
 * CPU that stops asking gets the overrun it would have got.
 */
#include "fdc.h"
#include <string.h>
#ifdef TRACE
#include <stdio.h>
#endif

enum { P_CMD, P_EXEC, P_RESULT };
#define OVERRUN_US 3000 /* long, for loaders with the firmware's interrupts on (Skweek) */
#define FIRST_US 20000

static void result(fdc_t *f, int n)
{
    f->phase = P_RESULT;
    f->nres = n;
    f->pres = 0;
}

void fdc_reset(fdc_t *f)
{
    f->motor = 0;
    f->phase = P_CMD;
    f->ncmd = 0;
    f->led = 0;
    memset(f->cyl, 0, 4);
    memset(f->seekdone, 0, 4);
    f->idpos = 0;
}

int fdc_insert(fdc_t *f, uint8_t *img, uint32_t size)
{
    f->img = 0;
    f->tracks = 0;
    f->dirty = 0;
    memset(f->track, 0, sizeof(f->track));
    if (!img || size < 0x200)
        return 0;
    const int ext = !memcmp(img, "EXTENDED", 8);
    if (!ext && memcmp(img, "MV - CPC", 8))
        return 0;
    int t = img[0x30], s = img[0x31];
    if (s < 1 || s > 2)
        s = 1;
    if (t > 86)
        t = 86;
    uint32_t p = 0x100;
    for (int i = 0; i < t * s; i++)
    {
        const uint32_t n = ext ? img[0x34 + i] * 256u : img[0x32] | img[0x33] << 8;
        if (n && p + 0x100 <= size && !memcmp(img + p, "Track-Info", 10))
            f->track[i % s][i / s] = p;
        p += n;
    }
    f->img = img;
    f->size = size;
    f->tracks = t;
    f->sides = s;
    f->extended = ext;
    return 1;
}

/* the drive's track under the head, NULL: nothing written there */
static uint8_t *trackblock(fdc_t *f, int side)
{
    const int c = f->cyl[0];
    if (!f->img || c >= 86 || side >= f->sides || !f->track[side][c])
        return 0;
    return f->img + f->track[side][c];
}

static uint32_t stored(fdc_t *f, const uint8_t *tb, const uint8_t *id)
{
    if (f->extended)
        return id[6] | id[7] << 8;
    return 128u << (tb[0x14] & 7);
}

static uint8_t *sectordata(fdc_t *f, uint8_t *tb, int i)
{
    uint32_t p = 0x100;
    for (int k = 0; k < i; k++)
        p += stored(f, tb, tb + 0x18 + 8 * k);
    return tb + p;
}

const uint8_t *fdc_sector(fdc_t *f, int cyl, int side, int r, uint32_t *len)
{
    if (!f->img || cyl >= 86 || !f->track[side][cyl])
        return 0;
    uint8_t *tb = f->img + f->track[side][cyl];
    for (int i = 0; i < tb[0x15] && i < 29; i++)
        if (tb[0x18 + 8 * i + 2] == r)
        {
            *len = stored(f, tb, tb + 0x18 + 8 * i);
            uint8_t *d = sectordata(f, tb, i);
            return d + *len <= f->img + f->size ? d : 0;
        }
    return 0;
}

int fdc_first(fdc_t *f, int cyl)
{
    if (!f->img || cyl >= 86 || !f->track[0][cyl])
        return -1;
    const uint8_t *tb = f->img + f->track[0][cyl];
    int m = -1;
    for (int i = 0; i < tb[0x15] && i < 29; i++)
        if (m < 0 || tb[0x18 + 8 * i + 2] < m)
            m = tb[0x18 + 8 * i + 2];
    return m;
}

static int ready(fdc_t *f) { return f->img && f->motor && (f->cmd[1] & 3) == 0; }

static void rwresult(fdc_t *f)
{
    f->res[0] = f->st0 | (f->cmd[1] & 7);
    f->res[1] = f->st1;
    f->res[2] = f->st2;
    memcpy(f->res + 3, f->cmd + 2, 4);
    result(f, 7);
}

/* The sector the command asks for: 0 and the result phase when there is none */
static int find(fdc_t *f)
{
    uint8_t *tb = trackblock(f, f->cmd[1] >> 2 & 1);
    const int n = tb ? tb[0x15] < 29 ? tb[0x15] : 29 : 0;
    const int skip = f->cmd[0] & 0x20;
    const int wantdel = (f->cmd[0] & 0x1f) == 0x0c;
    if (!n)
    {
        f->st0 |= 0x40;
        f->st1 |= 0x01; /* missing address mark */
        rwresult(f);
        return 0;
    }
again:
    for (int k = 0; k < n; k++)
    {
        const int i = (f->idpos + k) % n;
        uint8_t *id = tb + 0x18 + 8 * i;
        if (id[0] != f->cmd[2])
        {
            f->st2 |= id[0] == 0xff ? 0x02 : 0x10;
            continue;
        }
        if (id[2] != f->cmd[4] || id[1] != f->cmd[3] || id[3] != f->cmd[5])
            continue;
        f->st2 &= ~0x12;
        f->id = id;
        f->idpos = (i + 1) % n;
        f->secst1 = id[4];
        f->secst2 = id[5];
        f->data = sectordata(f, tb, i);
        f->have = stored(f, tb, id);
        f->len = f->cmd[5] ? 128u << (f->cmd[5] > 7 ? 7 : f->cmd[5]) : f->cmd[8] < 128 ? f->cmd[8] : 128;
        f->weak = 0;
        if (f->have >= 2 * f->len && f->len)
        { /* several readings of a weak sector */
            static uint8_t turn;
            const uint32_t copies = f->have / f->len;
            f->data += (turn++ % copies) * f->len;
            f->have = f->len;
        }
        if (f->data + f->have > f->img + f->size)
            f->have = f->data < f->img + f->size ? (uint32_t)(f->img + f->size - f->data) : 0;
        f->stop = 0;
        const int del = (id[5] & 0x40) != 0;
        if (!f->writing && del != wantdel)
        {
            if (skip)
            {
                if (f->cmd[4] == f->cmd[6])
                {
                    f->st2 |= 0x40;
                    f->st0 |= 0x40;
                    f->st1 |= 0x80;
                    rwresult(f);
                    return 0;
                }
                f->cmd[4]++;
                goto again;
            }
            f->st2 |= 0x40;
            f->stop = 1;
        }
        else
            f->secst2 &= ~0x40;
        f->pos = 0;
        return 1;
    }
    f->st0 |= 0x40;
    f->st1 |= 0x04; /* no data */
    rwresult(f);
    return 0;
}

/* a whole sector has gone by */
static void sectorend(fdc_t *f)
{
    if (!f->writing)
    {
        if (f->secst1 & 0x20 || f->secst2 & 0x20)
        { /* CRC error */
            f->st0 |= 0x40;
            f->st1 |= f->secst1 & 0x25;
            f->st2 |= f->secst2 & 0x21;
            rwresult(f);
            return;
        }
        f->st1 |= f->secst1 & 0x05;
        f->st2 |= f->secst2 & 0x01;
    }
    if (f->stop)
    {
        f->st0 |= f->cmd[4] == f->cmd[6] ? 0x40 : 0;
        f->st1 |= f->cmd[4] == f->cmd[6] ? 0x80 : 0;
        rwresult(f);
        return;
    }
    if (f->cmd[4] == f->cmd[6])
    {
        if (f->cmd[0] & 0x80 && !(f->cmd[1] & 4) && f->sides > 1)
        { /* multi-track: on with the other side */
            f->cmd[1] |= 4;
            f->cmd[3] = 1;
            f->cmd[4] = 1;
        }
        else
        {
            f->st0 |= 0x40; /* the CPC has no terminal count */
            f->st1 |= 0x80;
            rwresult(f);
            return;
        }
    }
    else
        f->cmd[4]++;
    find(f);
}

static void readtrack(fdc_t *f)
{ /* READ TRACK: the sectors as they come, cmd[6] of them */
    uint8_t *tb = trackblock(f, f->cmd[1] >> 2 & 1);
    const int n = tb ? tb[0x15] : 0;
    if (f->scan >= f->cmd[6] || f->scan >= n)
    {
        f->st0 |= n ? 0 : 0x40;
        f->st1 |= n ? 0 : 1;
        if (n)
        {
            f->st0 |= 0x40;
            f->st1 |= 0x80;
        }
        rwresult(f);
        return;
    }
    f->data = sectordata(f, tb, f->scan);
    f->have = stored(f, tb, tb + 0x18 + 8 * f->scan);
    f->len = f->cmd[5] ? 128u << (f->cmd[5] & 7) : 128;
    if (f->have > f->len)
        f->have = f->len;
    f->pos = 0;
    f->scan++;
}

static void start(fdc_t *f, uint32_t now)
{
    const int d = f->cmd[1] & 3, side = f->cmd[1] >> 2 & 1;
#ifdef TRACE
    printf("%10u:", now);
    for (int i = 0; i < f->ncmd; i++)
        printf(" %02x", f->cmd[i]);
    printf("  cyl %d\n", f->cyl[0]);
#endif
    f->st0 = f->st1 = f->st2 = 0;
    f->writing = 0;
    f->ncmd = 0;
    f->last = now + FIRST_US;
    switch (f->cmd[0] & 0x1f)
    {
    case 0x03: /* specify */
        f->phase = P_CMD;
        return;
    case 0x04: /* sense drive */
        f->res[0] = f->cmd[1] & 7;
        if (d == 0)
            f->res[0] |= (f->img && f->motor ? 0x20 : 0) | (f->cyl[0] == 0 ? 0x10 : 0) | (f->img && f->sides > 1 ? 8 : 0);
        result(f, 1);
        return;
    case 0x07: /* recalibrate */
    case 0x0f: /* seek */
        if (d == 0)
            f->cyl[0] = (f->cmd[0] & 0x1f) == 7 ? 0 : f->cmd[2] < 86 ? f->cmd[2] : 85;
        f->seekdone[d] = 0x20 | (d ? 0x48 : ready(f) ? 0 : 0x48) | (f->cmd[1] & 7);
        f->led = 25;
        f->idpos = 0;
        f->phase = P_CMD;
        return;
    case 0x08: /* sense interrupt */
        for (int i = 0; i < 4; i++)
            if (f->seekdone[i])
            {
                f->res[0] = f->seekdone[i];
                f->res[1] = f->cyl[i];
                f->seekdone[i] = 0;
                result(f, 2);
                return;
            }
        f->res[0] = 0x80;
        result(f, 1);
        return;
    case 0x0a: /* read ID */
    {
        uint8_t *tb = ready(f) ? trackblock(f, side) : 0;
        f->led = 25;
        if (!tb || !tb[0x15])
        {
            f->st0 = ready(f) ? 0x40 : 0x48;
            f->st1 = ready(f) ? 0x01 : 0;
        }
        else
        {
            f->idpos %= tb[0x15];
            memcpy(f->cmd + 2, tb + 0x18 + 8 * f->idpos, 4);
            f->idpos = (f->idpos + 1) % tb[0x15];
        }
        rwresult(f);
        return;
    }
    case 0x05:
    case 0x09: /* write */
        f->writing = 1;
        /* fall through */
    case 0x06:
    case 0x0c: /* read */
        f->led = 25;
        if (!ready(f))
        {
            f->st0 = 0x48;
            rwresult(f);
            return;
        }
        f->phase = P_EXEC;
        find(f);
        return;
    case 0x02: /* read track */
        f->led = 25;
        if (!ready(f))
        {
            f->st0 = 0x48;
            rwresult(f);
            return;
        }
        f->phase = P_EXEC;
        f->scan = 0;
        readtrack(f);
        return;
    case 0x0d: /* format: what the disc already is, wiped */
        if (!ready(f))
        {
            f->st0 = 0x48;
            rwresult(f);
            return;
        }
        f->phase = P_EXEC;
        f->writing = 2;
        f->fmtn = 0;
        f->pos = 0;
        f->len = f->cmd[3] * 4;
        return;
    default:
        f->res[0] = 0x80;
        result(f, 1);
        return;
    }
}

static void overrun(fdc_t *f, uint32_t now)
{
    if (f->phase == P_EXEC && (int32_t)(now - f->last) > OVERRUN_US)
    {
        f->st0 |= 0x40;
        f->st1 |= 0x10;
        rwresult(f);
    }
}

uint8_t fdc_status(fdc_t *f, uint32_t now)
{
    overrun(f, now);
    switch (f->phase)
    {
    case P_CMD:
        return 0x80 | (f->ncmd ? 0x10 : 0);
    case P_EXEC:
        return f->writing ? 0xb0 : 0xf0;
    default:
        return 0xd0;
    }
}

uint8_t fdc_read(fdc_t *f, uint32_t now)
{
    overrun(f, now);
    if (f->phase == P_EXEC && !f->writing)
    {
        const uint8_t v = f->pos < f->have ? f->data[f->pos] : 0xe5;
        f->last = now;
        if (++f->pos >= f->len)
        {
            if ((f->cmd[0] & 0x1f) == 2)
                readtrack(f);
            else
                sectorend(f);
        }
        return v;
    }
    if (f->phase == P_RESULT)
    {
        const uint8_t v = f->res[f->pres++];
        if (f->pres >= f->nres)
            f->phase = P_CMD;
        return v;
    }
    return 0xff;
}

void fdc_write(fdc_t *f, uint32_t now, uint8_t v)
{
    static const uint8_t lens[32] = {1, 1, 9, 3, 2, 9, 9, 2, 1, 9, 2, 1, 9, 6, 1, 3,
                                     1, 9, 1, 1, 1, 1, 1, 1, 1, 9, 1, 1, 1, 9, 1, 1};
    overrun(f, now);
    if (f->phase == P_EXEC && f->writing)
    {
        f->last = now;
        if (f->writing == 2)
        {
            if (++f->pos >= f->len)
            {
                uint8_t *tb = trackblock(f, f->cmd[1] >> 2 & 1);
                if (tb)
                {
                    uint32_t n = 0;
                    for (int i = 0; i < tb[0x15] && i < 29; i++)
                        n += stored(f, tb, tb + 0x18 + 8 * i);
                    if (tb + 0x100 + n <= f->img + f->size)
                        memset(tb + 0x100, f->cmd[5], n);
                    f->dirty = 1;
                }
                rwresult(f);
            }
            return;
        }
        if (f->pos < f->have)
        {
            f->data[f->pos] = v;
            f->dirty = 1;
        }
        if (++f->pos >= f->len)
            sectorend(f);
        return;
    }
    if (f->phase != P_CMD)
        return;
    if (!f->ncmd)
        f->want = lens[v & 0x1f];
    f->cmd[f->ncmd++] = v;
    if (f->ncmd >= f->want)
        start(f, now);
}

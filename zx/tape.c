/*
 * TAP and TZX (1.20). tape_next() is asked for one stretch at a time: how long
 * the level stays, and whether an edge comes after it.
 */
#include "tape.h"
#include <string.h>

enum { P_BLOCK, P_PILOT, P_SYNC1, P_SYNC2, P_DATA, P_TONE, P_PULSES, P_DIRECT, P_CSW, P_PAUSE, P_GDB_SYM, P_GDB_DATA, P_QUIET };

#define B(p) ((p) < t->size ? d[p] : 0)
#define W(p) (B(p) | B((p) + 1) << 8)
#define T3(p) (W(p) | (uint32_t)B((p) + 2) << 16)
#define D4(p) (W(p) | (uint32_t)W((p) + 2) << 16)

/* the length of the block at p, its number included */
static uint32_t blocklen(const tape_t *t, const uint8_t *d, uint32_t p)
{
    const uint32_t q = p + 1;
    switch (B(p))
    {
    case 0x10: return 5 + W(q + 2);
    case 0x11: return 19 + T3(q + 15);
    case 0x12: return 5;
    case 0x13: return 2 + 2 * B(q);
    case 0x14: return 11 + T3(q + 7);
    case 0x15: return 9 + T3(q + 5);
    case 0x20: return 3;
    case 0x21: return 2 + B(q);
    case 0x22: return 1;
    case 0x23: return 3;
    case 0x24: return 3;
    case 0x25: return 1;
    case 0x26: return 3 + 2 * W(q);
    case 0x27: return 1;
    case 0x28: return 3 + W(q);
    case 0x30: return 2 + B(q);
    case 0x31: return 3 + B(q + 1);
    case 0x32: return 3 + W(q);
    case 0x33: return 2 + 3 * B(q);
    case 0x34: return 9;
    case 0x35: return 21 + D4(q + 16);
    case 0x40: return 5 + T3(q + 1);
    case 0x5a: return 10;
    default: return 5 + D4(q); /* 18, 19, 2A, 2B, and any that come later */
    }
}

void tape_rewind(tape_t *t)
{
    t->pos = t->tzx ? 10 : 0;
    t->cur = t->pos;
    t->phase = P_BLOCK;
    t->level = t->playing = t->ended = 0;
    t->loops = t->calls = 0;
    t->pause = 0;
}

void tape_open(tape_t *t, const uint8_t *d, uint32_t size)
{
    memset(t, 0, sizeof(*t));
    t->size = size;
    t->tzx = size > 10 && !memcmp(d, "ZXTape!\x1a", 8);
    tape_rewind(t);
}

int tape_model(const uint8_t *d, uint32_t size)
{
    tape_t tt, *t = &tt;
    tape_open(t, d, size);
    if (!t->tzx)
        return 0;
    int m = 0;
    for (uint32_t p = 10; p < size; p += blocklen(t, d, p))
        if (d[p] == 0x33)
            for (int i = 0; i < B(p + 1); i++)
            { /* computers: 0-1 16K, 48K, 3 128K, 4 +2, 5 +2A/+3 */
                const uint32_t q = p + 2 + 3 * i;
                if (B(q))
                    continue;
                const int id = B(q + 1), how = B(q + 2);
                if (how < 2 && id >= 3 && id <= 5)
                    m = 128;
                else if (how == 1 && id < 3 && !m)
                    m = 48;
                else if (how == 3 && id == 3)
                    return 48; /* does not run on a 128K */
            }
    return m;
}

static void standard(tape_t *t, const uint8_t *d, uint32_t p, uint32_t n)
{
    t->pilot = 2168, t->sync1 = 667, t->sync2 = 735, t->zero = 855, t->one = 1710;
    t->pulses = B(p) < 128 ? 8063 : 3223;
    t->data = p, t->left = n, t->last = 8, t->bit = 0;
    t->phase = P_PILOT;
}

const uint8_t *tape_rom(tape_t *t, const uint8_t *d, uint32_t *len, uint32_t *after)
{
    if (t->phase != P_BLOCK && t->phase != P_PAUSE && t->phase != P_QUIET && !(t->phase == P_PILOT))
        return 0;
    uint32_t p = t->phase == P_PILOT ? t->cur : t->pos;
    if (!t->tzx)
    {
        if (p + 2 > t->size)
            return 0;
        *len = W(p);
        *after = p + 2 + *len;
        return p + 2 + *len <= t->size ? d + p + 2 : 0;
    }
    if (t->loops || t->calls)
        return 0;
    while (p < t->size)
    {
        const int k = d[p];
        uint32_t a = 0, n = 0;
        if (k == 0x10)
            a = p + 5, n = W(p + 3);
        else if (k == 0x11 && W(p + 1) > 2000 && W(p + 1) < 2400 && W(p + 7) > 800 && W(p + 7) < 900 && W(p + 9) > 1600 &&
                 W(p + 9) < 1800 && B(p + 13) == 8)
            a = p + 19, n = T3(p + 16);
        else if (!(k >= 0x30 && k <= 0x35) && k != 0x21 && k != 0x22 && k != 0x5a)
            return 0;
        if (a)
        {
            *len = n;
            *after = a + n;
            return a + n <= t->size ? d + a : 0;
        }
        p += blocklen(t, d, p);
    }
    return 0;
}

/* starts the block at pos; 0: nothing that is heard */
static int start(tape_t *t, const uint8_t *d, int *flags)
{
    if (t->pos >= t->size)
    {
        t->playing = 0;
        *flags |= TAPE_END;
        return 1;
    }
    const uint32_t p = t->pos;
    t->cur = p;
    if (!t->tzx)
    {
        const uint32_t n = W(p);
        t->pos = p + 2 + n;
        if (!n)
            return 0;
        standard(t, d, p + 2, n);
        t->pause = 1000;
        return 1;
    }
    t->pos = p + blocklen(t, d, p);
    switch (d[p])
    {
    case 0x10:
        t->pause = W(p + 1);
        standard(t, d, p + 5, W(p + 3));
        return 1;
    case 0x11:
        t->pilot = W(p + 1), t->sync1 = W(p + 3), t->sync2 = W(p + 5), t->zero = W(p + 7), t->one = W(p + 9);
        t->pulses = W(p + 11), t->last = B(p + 13), t->pause = W(p + 14);
        t->data = p + 19, t->left = T3(p + 16), t->bit = 0;
        t->phase = t->pulses ? P_PILOT : P_SYNC1;
        return 1;
    case 0x12:
        t->plen = W(p + 1), t->pulses = W(p + 3);
        t->phase = P_TONE;
        return t->pulses != 0 ? 1 : (t->phase = P_BLOCK, 0);
    case 0x13:
        t->pulses = B(p + 1), t->data = p + 2;
        t->phase = P_PULSES;
        return t->pulses != 0 ? 1 : (t->phase = P_BLOCK, 0);
    case 0x14:
        t->zero = W(p + 1), t->one = W(p + 3), t->last = B(p + 5), t->pause = W(p + 6);
        t->data = p + 11, t->left = T3(p + 8), t->bit = 0;
        t->phase = P_DATA;
        return 1;
    case 0x15:
        t->plen = W(p + 1), t->pause = W(p + 3), t->last = B(p + 5), t->left = T3(p + 6);
        t->data = p + 9, t->bit = 0;
        t->phase = P_DIRECT;
        return 1;
    case 0x18: /* CSW recording: run lengths only, not the compressed kind */
        t->pause = W(p + 5);
        if (B(p + 10) != 1 || !T3(p + 7))
            return 0;
        t->csw = 3500000 / T3(p + 7);
        t->data = p + 15, t->left = D4(p + 1) - 10;
        t->phase = P_CSW;
        return 1;
    case 0x19: /* generalized data */
        t->pause = W(p + 5);
        {
            uint32_t *g = t->gp;
            const uint32_t totp = D4(p + 7), npp = B(p + 11), asp = B(p + 12) ? B(p + 12) : 256, totd = D4(p + 13);
            const uint32_t npd = B(p + 17), asd = B(p + 18) ? B(p + 18) : 256;
            uint32_t q = p + 19;
            g[0] = q; /* pilot symbols */
            g[1] = npp;
            if (totp)
                q += asp * (1 + 2 * npp);
            g[2] = q; /* the PRLE: symbol, times */
            if (totp)
                q += 3 * totp;
            g[3] = q; /* data symbols */
            g[4] = npd;
            if (totd)
                q += asd * (1 + 2 * npd);
            t->data = q;
            g[5] = totd;
            uint32_t nb = 0;
            while ((1u << nb) < asd)
                nb++;
            g[6] = nb;    /* bits of a symbol */
            g[7] = 0;     /* pulse within the symbol << 16 | times it has been played */
            t->pulses = totp;
            t->left = totd;
            t->bit = 0;
            t->phase = totp ? P_GDB_SYM : P_GDB_DATA;
        }
        return 1;
    case 0x20:
        t->pause = W(p + 1);
        if (!t->pause)
        {
            *flags |= TAPE_STOP;
            t->playing = 0;
            return 1;
        }
        t->phase = P_PAUSE;
        return 1;
    case 0x23:
        t->pos = p;
        for (int n = (int16_t)W(p + 1); n; n += n < 0 ? 1 : -1)
        {
            if (n > 0)
                t->pos += blocklen(t, d, t->pos);
            else
            {
                uint32_t q = 10;
                while (q < t->pos && q + blocklen(t, d, q) < t->pos)
                    q += blocklen(t, d, q);
                t->pos = q;
            }
        }
        return 0;
    case 0x24:
        t->loops = W(p + 1), t->loop = t->pos;
        return 0;
    case 0x25:
        if (t->loops && --t->loops)
            t->pos = t->loop;
        return 0;
    case 0x26:
        if (t->calls < W(p + 1))
        {
            const int n = (int16_t)W(p + 3 + 2 * t->calls);
            t->callat = p;
            uint32_t q = p;
            for (int i = 0; i < n; i++)
                q += blocklen(t, d, q);
            if (n > 0)
                t->pos = q;
            t->calls++;
        }
        else
            t->calls = 0;
        return 0;
    case 0x27:
        if (t->calls)
            t->pos = t->callat;
        return 0;
    case 0x2a:
        if (t->is48)
        {
            *flags |= TAPE_STOP;
            t->playing = 0;
            return 1;
        }
        return 0;
    case 0x2b:
        *flags |= B(p + 5) ? TAPE_HIGH : TAPE_LOW;
        return 0;
    }
    return 0;
}

static uint32_t endblock(tape_t *t)
{
    t->phase = t->pause ? P_PAUSE : P_BLOCK;
    return 0;
}

/* a pulse of a generalized symbol: its length, or 0 when the symbol is over */
static uint32_t gpulse(tape_t *t, const uint8_t *d, uint32_t table, uint32_t np, uint32_t sym, int *flags)
{
    const uint32_t q = table + sym * (1 + 2 * np), k = t->gp[7] >> 16;
    if (k >= np)
        return 0;
    const uint32_t n = W(q + 1 + 2 * k);
    if (!n)
        return 0;
    if (!k)
        switch (B(q) & 3)
        {
        case 1: *flags |= TAPE_KEEP; break;
        case 2: *flags |= TAPE_LOW; break;
        case 3: *flags |= TAPE_HIGH; break;
        }
    t->gp[7] += 0x10000;
    return n;
}

/* Every stretch begins with an edge, unless a flag says otherwise */
uint32_t tape_next(tape_t *t, const uint8_t *d, uint32_t tms, int *flags)
{
    uint32_t n;
    *flags = 0;
    for (int guard = 0; guard < 100000; guard++)
    {
        switch (t->phase)
        {
        case P_BLOCK:
            if (t->pos >= t->size && !t->ended)
            { /* the edge that ends the last pulse */
                t->ended = 1;
                return 20 * tms;
            }
            if (start(t, d, flags) && !t->playing)
                return 0;
            continue;
        case P_PILOT:
            if (t->pulses)
            {
                t->pulses--;
                return t->pilot;
            }
            t->phase = P_SYNC1;
            continue;
        case P_SYNC1:
            t->phase = P_SYNC2;
            if (t->sync1)
                return t->sync1;
            continue;
        case P_SYNC2:
            t->phase = P_DATA;
            if (t->sync2)
                return t->sync2;
            continue;
        case P_DATA: /* two pulses a bit: `bit` counts them */
            if (!t->left)
            {
                endblock(t);
                continue;
            }
            n = B(t->data) << (t->bit >> 1) & 0x80 ? t->one : t->zero;
            if (++t->bit >= (t->left == 1 ? 2 * t->last : 16))
            {
                t->bit = 0;
                t->data++;
                t->left--;
            }
            return n;
        case P_TONE:
            if (!t->pulses)
            {
                t->phase = P_BLOCK;
                continue;
            }
            t->pulses--;
            return t->plen;
        case P_PULSES:
            if (!t->pulses)
            {
                t->phase = P_BLOCK;
                continue;
            }
            t->pulses--;
            t->data += 2;
            n = W(t->data - 2);
            if (n)
                return n;
            continue;
        case P_DIRECT:
            if (!t->left)
            {
                endblock(t);
                continue;
            }
            {
                const int lev = B(t->data) << t->bit & 0x80;
                n = 0;
                do
                {
                    n += t->plen;
                    if (++t->bit >= (t->left == 1 ? t->last : 8))
                    {
                        t->bit = 0;
                        t->data++;
                        t->left--;
                    }
                } while (t->left && (B(t->data) << t->bit & 0x80) == lev && n < 60000);
                *flags |= lev ? TAPE_HIGH : TAPE_LOW;
                return n;
            }
        case P_CSW:
            if (!t->left)
            {
                endblock(t);
                continue;
            }
            n = B(t->data++);
            t->left--;
            if (!n && t->left >= 4)
            {
                n = D4(t->data);
                t->data += 4;
                t->left -= 4;
            }
            return n * t->csw;
        case P_GDB_SYM:
        {
            const uint32_t e = t->gp[2];
            if (!t->pulses)
            {
                t->gp[7] = 0;
                t->phase = P_GDB_DATA;
                continue;
            }
            n = gpulse(t, d, t->gp[0], t->gp[1], B(e), flags);
            if (n)
                return n;
            t->gp[7] = (t->gp[7] & 0xffff) + 1;
            if (t->gp[7] >= (uint32_t)W(e + 1))
            {
                t->gp[7] = 0;
                t->gp[2] += 3;
                t->pulses--;
            }
            continue;
        }
        case P_GDB_DATA:
        {
            if (!t->left)
            {
                endblock(t);
                continue;
            }
            const uint32_t nb = t->gp[6];
            const uint32_t sym = nb ? (uint32_t)(B(t->data) << t->bit & 0xff) >> (8 - nb) : 0;
            n = gpulse(t, d, t->gp[3], t->gp[4], sym, flags);
            if (n)
                return n;
            t->gp[7] = 0;
            t->bit += nb;
            if (t->bit >= 8)
                t->bit = 0, t->data++;
            t->left--;
            continue;
        }
        case P_PAUSE: /* one more edge, a millisecond, and then low */
            t->phase = P_QUIET;
            return tms;
        case P_QUIET:
            t->phase = P_BLOCK;
            *flags |= TAPE_LOW;
            n = t->pause > 1 ? t->pause - 1 : 0;
            t->pause = 0;
            if (n)
                return n * tms;
            continue;
        }
    }
    t->playing = 0;
    *flags |= TAPE_END;
    return 0;
}

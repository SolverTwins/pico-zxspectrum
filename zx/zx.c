/*
 * ZX Spectrum 48K, 128K and +3: Z80A, ULA, AY-3-8912, uPD765A.
 *
 * The CPU runs to the end of the picture. Whatever depends on the moment asks
 * for it: the pages the ULA shares with the CPU have no entry in the page
 * table, so that each access there comes here, waits as the real one does and,
 * when it writes, has the picture drawn up to that point first. The same goes
 * for the border, the pages and the sound. That is what border effects,
 * more colours than there are and beeper music need.
 */
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include "../core/ay.h"
#include "../core/gr_port.h"
#include "../core/machine.h"
#include "../core/z80.h"
#include "../cpc/fdc.h"
#include "padmap.h"
#include "tape.h"
#include "rom.h"

const char hc_name[] = "pico-Spectrum";
const char hc_extensions[] = ".z80 .sna .tap .tzx .dsk .run";
const hc_run_t hc_runs[] = {
    {"ZX Spectrum 48K", "model=48\n", 0},
    {"ZX Spectrum 128K", "model=128\n", 0},
    {"ZX Spectrum +2", "model=128\nrom=/BIOS/ZX/plus2.rom\n", "/BIOS/ZX/plus2.rom"},
    {"ZX Spectrum +3", "model=3\n", "/BIOS/plus3.rom"},
    {"ZX Spectrum 48K Spanish", "model=48\nrom=/BIOS/ZX/48es.rom\n", "/BIOS/ZX/48es.rom"},
    {"ZX Spectrum 128K Spanish", "model=128\nrom=/BIOS/ZX/128es.rom\n", "/BIOS/ZX/128es.rom"},
    {"ZX Spectrum +2 Spanish", "model=128\nrom=/BIOS/ZX/plus2es.rom\n", "/BIOS/ZX/plus2es.rom"},
    {"Inves Spectrum +", "model=48\nrom=/BIOS/ZX/inves.rom\n", "/BIOS/ZX/inves.rom"},
    {0, 0, 0}};

enum { M48, M128, MP3 };
typedef struct
{
    int line, frame;    /* T states */
    int contended;      /* the first T the ULA makes wait */
    int pixel;          /* the T of the first dot */
    int intlen, ms;     /* T of the interrupt, and of a millisecond */
} timing_t;
static const timing_t GR_RAM_CONST timings[3] = {{224, 69888, 14335, 14336, 32, 3500},
                                                 {228, 70908, 14361, 14362, 36, 3547},
                                                 {228, 70908, 14361, 14365, 32, 3547}};
static const uint8_t GR_RAM_CONST wait48[8] = {6, 5, 4, 3, 2, 1, 0, 0}, waitp3[8] = {1, 0, 7, 6, 5, 4, 3, 2};

typedef struct
{
    z80_t cpu;
    ay_t ay;
    tape_t tape;
    uint8_t model, border, p7ffd, p1ffd, spk, mic, ear, paper; /* paper: sound output of the ULA */
    int end;      /* the T at which cpu.icount is 0 */
    int edge;     /* T of the tape's next edge */
    int over;     /* T this picture began late */
    uint32_t frames;
    uint32_t us;  /* of the start of this picture, for the disc drive */
    uint8_t tapeauto, tapeidle;
} zx_t;

static zx_t s;
static fdc_t fdc;
static uint8_t ram[8][0x4000] __attribute__((aligned(4)));
static hc_host_t host;
static timing_t tm;
static const uint8_t *waits;
static const uint8_t *rom[4]; /* of this model */
static uint8_t *p3rom, *romcopy, *ownrom; /* ownrom: the one a .run file names */
static uint32_t ownsize;
static uint8_t *map_ram[4];   /* the RAM at each 16K, NULL over a ROM */
static uint8_t contends[4];
static uint8_t hide[256];     /* what a write to a ROM changes */
static const uint8_t *screen;

static uint8_t keyrow[16], typerow[16], kempston;
static const uint8_t *tapedata;
static uint32_t earreads, looks;
static int eart;
static uint8_t earb;

int hc_optval[8];
static const char *const model_names[] = {"Auto", "48K", "128K", "+3"};
static const char *const joy_names[] = {"Its file", "Kempston", "Sinclair 1", "Sinclair 2", "Cursor", "QAOP+Space"};
static const char *const tape_names[] = {"Fast", "Real speed"};
static const char *const snd_names[] = {"Stereo ABC", "Mono"};
enum { O_MODEL, O_JOY, O_TAPE, O_SND };
const hc_option_t hc_options[] = {
    {"Computer", "Tapes run on a 128K by default", 4, model_names, 0, 1},
    {"Pad plays as", "Its file: the .cfg beside it", 6, joy_names, 0, 0},
    {"Tapes load", "Fast: as fast as it can", 2, tape_names, 0, 0},
    {"Sound", "A left, B centre, C right", 2, snd_names, 0, 0},
};
const int hc_noptions = 4;

static inline int now(void) { return s.end - s.cpu.icount; }

/* ------------------------------------------------------------------ sound */
static int16_t *audio;
static int nsamples, st;         /* st: the T up to which there is sound */
static int samplelen, sampleend; /* 24.8 fixed point T */
static int32_t area, dc[2], aysum[3];
static int ayclk, aysteps, level;

static void setlevel(void) { level = (s.spk ? 7200 : 0) + (s.mic ? 900 : 0) + (s.ear && s.tape.playing ? 1100 : 0); }

static void GR_HOT(sample)(void)
{
    const int len = samplelen >> 8;
    int32_t l = area / len, r = l;
    area = 0;
    if (aysteps)
    {
        const int32_t a = aysum[0] / aysteps, b = aysum[1] / aysteps, c = aysum[2] / aysteps;
        if (hc_optval[O_SND])
            l = r = l + (a + b + c) * 5 / 3;
        else
        {
            l += a * 5 / 2 + b * 5 / 3 + c * 5 / 6;
            r += c * 5 / 2 + b * 5 / 3 + a * 5 / 6;
        }
        aysum[0] = aysum[1] = aysum[2] = aysteps = 0;
    }
    /* without the constant part */
    dc[0] += (l * 256 - dc[0]) >> 9;
    dc[1] += (r * 256 - dc[1]) >> 9;
    l -= dc[0] >> 8, r -= dc[1] >> 8;
    if (audio && nsamples < HC_MAX_SAMPLES)
    {
        audio[2 * nsamples] = l > 32767 ? 32767 : l < -32768 ? -32768 : l;
        audio[2 * nsamples + 1] = r > 32767 ? 32767 : r < -32768 ? -32768 : r;
        nsamples++;
    }
}

static void GR_HOT(ayflush)(void)
{
    const int n = ayclk >> 4;
    if (n && s.model != M48)
    {
        ay_run(&s.ay, n, aysum);
        aysteps += n;
    }
    ayclk &= 15;
}

static void GR_HOT(sound)(int t)
{
    if (!audio)
    {
        st = t;
        return;
    }
    while (st < t)
    {
        const int e = sampleend >> 8, n = (t < e ? t : e) - st;
        area += level * n;
        ayclk += n;
        st += n;
        if (st >= e)
        {
            ayflush();
            sample();
            sampleend += samplelen;
        }
    }
}

/* ---------------------------------------------------------------- picture */
/* 320x240 of the picture: 32 dots of border at each side, 24 lines above and
 * below, in cells of 8 dots, 4 T each */
static uint16_t colour[16];
static int drawing, cy, cx, ct; /* the next cell, and its T */
static uint16_t *fb;
static uint8_t flash;

static void GR_HOT(draw)(int t)
{ /* the cells the beam has gone past at t */
    while (ct < t)
    {
        if (cy >= 240)
        {
            ct = 1 << 30;
            return;
        }
        if (!cx)
            fb = drawing ? host.line(cy) : 0;
        int n = (t - ct + 3) >> 2;
        if (n > 40 - cx)
            n = 40 - cx;
        ct += 4 * n;
        if (!fb)
            cx += n;
        else
        {
            const int y = cy - 24, inside = y >= 0 && y < 192;
            uint16_t *d = fb + 8 * cx;
            const uint8_t *bits = inside ? screen + ((y & 0xc0) << 5 | (y & 7) << 8 | (y & 0x38) << 2) - 4 : 0;
            const uint8_t *attr = inside ? screen + 0x1800 + (y >> 3) * 32 - 4 : 0;
            const uint32_t b = colour[s.border] * 0x10001u;
            for (; n; n--, cx++, d += 8)
            {
                if (!inside || cx < 4 || cx >= 36)
                {
                    uint32_t *w = (uint32_t *)d;
                    w[0] = w[1] = w[2] = w[3] = b;
                    continue;
                }
                uint32_t v = bits[cx];
                const uint32_t a = attr[cx];
                if (a & flash)
                    v ^= 0xff;
                const uint32_t ink = colour[(a & 7) | (a >> 3 & 8)], pap = colour[a >> 3 & 15], x = ink ^ pap;
                /* two dots at a time */
                const uint32_t p2 = pap * 0x10001u;
                uint32_t *w = (uint32_t *)d;
                w[0] = p2 ^ ((v & 0x80 ? x : 0) | (v & 0x40 ? x << 16 : 0));
                w[1] = p2 ^ ((v & 0x20 ? x : 0) | (v & 0x10 ? x << 16 : 0));
                w[2] = p2 ^ ((v & 0x08 ? x : 0) | (v & 0x04 ? x << 16 : 0));
                w[3] = p2 ^ ((v & 0x02 ? x : 0) | (v & 0x01 ? x << 16 : 0));
            }
        }
        if (cx == 40)
        {
            cx = 0;
            cy++;
            ct += tm.line - 160;
        }
    }
}

/* ----------------------------------------------------------------- memory */
static int GR_HOT(delay)(int t)
{
    const int o = t - tm.contended;
    if (o < 0 || o >= 192 * tm.line)
        return 0;
    const int x = o % tm.line;
    return x < 128 ? waits[x & 7] : 0;
}
#define WAIT(t) (z->icount -= delay(t))

static void map(void);

static uint8_t romload(z80_t *z);

static uint8_t GR_HOT(rd)(z80_t *z, uint16_t a)
{
    if (a < 0x4000)
    { /* the page of the ROM with LD-BYTES */
        if (a == 0x0556 && z->pc.w == 0x0556)
            return romload(z);
        return rom[s.model == M48 ? 0 : s.model == M128 ? s.p7ffd >> 4 & 1 : (s.p7ffd >> 4 & 1) | (s.p1ffd >> 1 & 2)][a];
    }
    if (contends[a >> 14])
        WAIT(now());
    return map_ram[a >> 14][a & 0x3fff];
}

static void GR_HOT(wr)(z80_t *z, uint16_t a, uint8_t v)
{
    uint8_t *m = map_ram[a >> 14];
    if (!m)
        return;
    if (contends[a >> 14])
        WAIT(now());
    if (m == screen && (a & 0x3fff) < 0x1b00)
    {
        const int t = now() + 3;
        if (ct < t)
            draw(t);
    }
    m[a & 0x3fff] = v;
}

static void GR_HOT(slot)(int k, uint8_t *m, const uint8_t *r, int wait)
{ /* 16K at k: RAM m, or the ROM r */
    z80_t *z = &s.cpu;
    map_ram[k] = m;
    contends[k] = wait;
    const int shown = m && (m == ram[5] || m == ram[7]);
    for (int i = 0; i < 64; i++)
    {
        const uint8_t *p = m ? m + i * 256 : r + i * 256;
        z->rd_page[k * 64 + i] = wait ? 0 : p;
        z->wr_page[k * 64 + i] = !m ? hide : wait || (shown && i < 0x1b) ? 0 : (uint8_t *)p;
    }
}

static uint8_t *had[4]; /* what the page tables have, so that only what changes is done */
static const uint8_t *hadrom;
static uint8_t hadwait[4];
static void GR_HOT(map)(void)
{
    uint8_t *m[4] = {0, ram[5], ram[2], ram[s.p7ffd & 7]};
    int r = 0;
    if (s.model == MP3)
    {
        r = (s.p7ffd >> 4 & 1) | (s.p1ffd >> 1 & 2);
        if (s.p1ffd & 1)
        {
            static const uint8_t all[4][4] = {{0, 1, 2, 3}, {4, 5, 6, 7}, {4, 5, 6, 3}, {4, 7, 6, 3}};
            for (int i = 0; i < 4; i++)
                m[i] = ram[all[s.p1ffd >> 1 & 3][i]];
        }
    }
    else if (s.model == M128)
        r = s.p7ffd >> 4 & 1;
    else
        m[3] = ram[0];
    for (int k = 0; k < 4; k++)
    {
        const int b = m[k] ? (int)(m[k] - ram[0]) >> 14 : 0;
        const int w = m[k] && (s.model == M48 ? k == 1 : s.model == M128 ? b & 1 : b & 4) ? 1 : 0;
        if (m[k] == had[k] && w == hadwait[k] && (m[k] || rom[r] == hadrom))
            continue;
        slot(k, m[k], rom[r], w);
        had[k] = m[k];
        hadwait[k] = w;
        if (!m[k])
        {
            hadrom = rom[r];
            /* where tapes are loaded from: only the ROM that has it */
            const uint8_t *l = rom[r] + 0x556;
            if (l[0] == 0x14 && l[1] == 0x08 && l[2] == 0x15 && l[3] == 0xf3)
                s.cpu.rd_page[5] = 0;
        }
    }
    screen = s.p7ffd & 8 && s.model != M48 ? ram[7] : ram[5];
}

/* ------------------------------------------------------------------- tape */
static void GR_HOT(tape)(int t)
{ /* the edges up to t */
    while (s.tape.playing && s.edge <= t)
    {
        int f;
        const int n = tape_next(&s.tape, tapedata, tm.ms, &f);
        if (s.edge > st)
            sound(s.edge);
        if (f & TAPE_LOW)
            s.ear = 0;
        else if (f & TAPE_HIGH)
            s.ear = 1;
        else if (!(f & (TAPE_KEEP | TAPE_STOP | TAPE_END)))
            s.ear ^= 1;
        setlevel();
        if (f & (TAPE_STOP | TAPE_END))
        {
            s.tape.playing = 0;
            s.tapeauto = 2;
            if (f & TAPE_END)
                tape_rewind(&s.tape); /* from the start, for whoever wants more */
            setlevel();
            return;
        }
        s.edge += n;
    }
}

static void playtape(int on)
{
    if (on && !s.tape.playing)
    {
        s.tape.playing = 1;
        if (s.edge < now())
            s.edge = now();
    }
    else if (!on)
    {
        s.tape.playing = 0;
        s.edge = 0;
    }
    setlevel();
}

static void poke(uint16_t a, uint8_t v)
{
    if (map_ram[a >> 14])
        map_ram[a >> 14][a & 0x3fff] = v;
}

/* LD-BYTES: the whole block at once. The opcode to run instead of its first. */
static uint8_t romload(z80_t *z)
{
    uint32_t len, after;
    if (!tapedata || hc_optval[O_TAPE] || !z->f.c || !s.tapeauto)
        return 0x14; /* INC D: as it was */
    const uint8_t *d = tape_rom(&s.tape, tapedata, &len, &after);
    if (!d && s.tape.phase == 0 && s.tape.pos >= s.tape.size)
    {
        tape_rewind(&s.tape);
        d = tape_rom(&s.tape, tapedata, &len, &after);
    }
    if (!d || len < 2)
        return 0x14;
    playtape(0);
    s.tape.pos = s.tape.cur = after;
    s.tape.phase = 0;
    s.tape.pause = 0;
    s.tapeauto = 2;
    s.tapeidle = 0;
    uint32_t want = z->de.w;
    /* it returns through 053F, which it leaves on the stack: some games load over that */
    z->sp.w -= 2;
    poke(z->sp.w, 0x3f), poke(z->sp.w + 1, 0x05);
    const uint8_t flag = z->af.b.h;
    z->f.c = 0;
    if (d[0] == flag)
    {
        uint8_t x = d[0];
        uint32_t i = 1;
        for (; want && i < len; i++, want--)
        {
            const uint16_t a = z->ix.w++;
            poke(a, d[i]);
            x ^= d[i];
            z->hl.b.l = d[i];
        }
        if (!want && i < len)
        {
            x ^= d[i];
            z->hl.b.h = 0;
            z->f.c = x == 0;
        }
        z->af.b.h = x;
        z->de.w = want;
    }
    return 0xc9; /* RET */
}

static void tapeframe(void)
{ /* plays while a program is listening */
    const uint16_t pc = s.cpu.pc.w;
    const int inrom = pc >= 0x0556 && pc < 0x0605 && !map_ram[0], loading = inrom || (earreads > 100 && earreads * 2 > looks);
    earreads = looks = 0;
    if (!s.tapeauto)
        return;
    if (loading)
    {
        s.tapeidle = inrom ? 55 : 0;
        if (s.tapeauto == 2)
        {
            s.tapeauto = 1;
            playtape(1);
        }
    }
    else if (s.tapeauto == 1 && s.tape.playing && ++s.tapeidle > 60)
    {
        playtape(0);
        s.tapeauto = 2;
    }
}

/* ------------------------------------------------------------------ ports */
static uint8_t GR_HOT(bus)(int t)
{ /* what the ULA is reading at t */
    if (s.model == MP3)
        return 0xff;
    const int o = t - tm.pixel - 1;
    if (o < 0 || o >= 192 * tm.line)
        return 0xff;
    const int x = o % tm.line, y = o / tm.line, k = x >> 2 & ~1;
    if (x >= 128 || x & 4)
        return 0xff;
    const int c = k + (x >> 1 & 1);
    return x & 1 ? screen[0x1800 + (y >> 3) * 32 + c] : screen[((y & 0xc0) << 5 | (y & 7) << 8 | (y & 0x38) << 2) + c];
}

static void GR_HOT(iowait)(z80_t *z, uint16_t port)
{
    if (s.model == MP3)
        return;
    const int high = (port & 0xc000) == 0x4000 || (contends[3] && port >= 0xc000), ula = !(port & 1);
    int t = now(), w = 0;
    if (high)
        w += delay(t);
    if (ula)
        w += delay(t + w + 1);
    else if (high)
    {
        w += delay(t + w + 1);
        w += delay(t + w + 2);
        w += delay(t + w + 3);
    }
    z->icount -= w;
}

static uint8_t GR_HOT(in)(z80_t *z, uint16_t port)
{
    iowait(z, port);
    const int t = now() + 3;
    if (!(port & 1))
    {
        uint8_t k = 0;
        for (int i = 0; i < 8; i++)
            if (!(port >> (8 + i) & 1))
                k |= keyrow[i] | typerow[i];
        /* a loader counts in B between one look at the tape and the next; one that reads the keys does not */
        const uint8_t b = s.cpu.bc.b.h, step = b - earb;
        if (t - eart < 500 && (step == 1 || step == 0xff))
            earreads++;
        eart = t, earb = b, looks++;
        if (s.tape.playing && s.edge <= t)
            tape(t);
        const int ear = s.tape.playing ? s.ear : s.model == MP3 ? 0 : s.spk;
        return 0xa0 | (~k & 0x1f) | ear << 6;
    }
    if ((port & 0xe0) == 0 || (port & 0xff) == 0x1f)
        return kempston;
    if (s.model != M48 && (port & 0xc002) == 0xc000)
    {
        sound(t);
        ayflush();
        /* a port that is an output reads back what was written: Match Day II looks at it */
        return s.ay.sel < 14 || s.ay.reg[7] >> (s.ay.sel - 8) & 1 ? s.ay.reg[s.ay.sel] : 0xff;
    }
    if (s.model == MP3)
    {
        const uint32_t us = s.us + (uint32_t)(t * 9 >> 5);
        if ((port & 0xf002) == 0x2000)
            return fdc_status(&fdc, us);
        if ((port & 0xf002) == 0x3000)
            return fdc_read(&fdc, us);
    }
    return bus(t);
}

static void GR_HOT(out)(z80_t *z, uint16_t port, uint8_t v)
{
    iowait(z, port);
    const int t = now() + 1;
    if (!(port & 1))
    {
        if ((v & 7) != s.border)
        {
            if (ct < t)
                draw(t);
            s.border = v & 7;
        }
        if ((v >> 4 & 1) != s.spk || (v >> 3 & 1) == s.mic)
        {
            if (s.tape.playing && s.edge <= t)
                tape(t);
            sound(t);
            s.spk = v >> 4 & 1;
            s.mic = !(v >> 3 & 1);
            setlevel();
        }
    }
    if (s.model == M48)
        return;
    if ((port & 0xc002) == 0xc000)
        s.ay.sel = v & 15;
    else if ((port & 0xc002) == 0x8000)
    {
        sound(t);
        ayflush();
        ay_write(&s.ay, s.ay.sel, v);
    }
    else if (s.model == M128 ? !(port & 0x8002) : (port & 0xc002) == 0x4000)
    {
        if (s.p7ffd & 0x20)
            return;
        if ((v ^ s.p7ffd) & 8 && ct < t)
            draw(t);
        s.p7ffd = v;
        map();
    }
    else if (s.model == MP3)
    {
        const uint32_t us = s.us + (uint32_t)(t * 9 >> 5);
        if ((port & 0xf002) == 0x1000)
        {
            fdc.motor = v >> 3 & 1;
            if (!(s.p7ffd & 0x20))
            {
                s.p1ffd = v;
                map();
            }
        }
        else if ((port & 0xf002) == 0x3000)
            fdc_write(&fdc, us, v);
    }
}

/* ---------------------------------------------------------------- picture */
static void GR_HOT(picture)(int16_t *a, int show)
{
    z80_t *z = &s.cpu;
    audio = a;
    nsamples = 0;
    st = s.over;
    samplelen = tm.frame * 256 / 882;
    sampleend = samplelen;
    while (sampleend >> 8 <= st)
        sampleend += samplelen;
    drawing = show;
    cx = cy = 0;
    ct = tm.pixel - 24 * tm.line - 16;
    fb = 0;
    flash = s.frames & 16 ? 0x80 : 0;
    /* the interrupt line is low for a while */
    z80_set_irq_line(z, 1);
    s.end = tm.intlen;
    z->icount = 0;
    if (s.over < tm.intlen)
        z80_run(z, tm.intlen - s.over);
    z80_set_irq_line(z, 0);
    const int t = s.over < tm.intlen ? now() : s.over;
    s.end = tm.frame;
    z->icount = 0;
    z80_run(z, tm.frame - t);
    s.over = now() - tm.frame;
    draw(tm.frame);
    if (s.tape.playing)
    {
        tape(tm.frame);
        s.edge -= tm.frame;
    }
    sound(tm.frame);
    s.frames++;
    s.us += 20000;
    tapeframe();
    audio = 0;
}

/* ------------------------------------------------------- typing by itself */
static char typing[40];
static int typepos = -1, typewait;
static const char matrix[] = "\1zxcvasdfgqwert1234509876poiuy\rlkjh \2mnb";

static void type(const char *t)
{
    snprintf(typing, sizeof(typing), "%s", t);
    typepos = 0;
    typewait = 0;
}
static void typestep(void)
{ /* a capital: with SYMBOL SHIFT */
    memset(typerow, 0, sizeof(typerow));
    if (typepos < 0)
        return;
    char ch = typing[typepos];
    if (!ch)
    {
        typepos = -1;
        return;
    }
    if (typewait < 4)
    {
        if (ch >= 'A' && ch <= 'Z')
        {
            typerow[7] |= 2;
            ch += 32;
        }
        const char *p = strchr(matrix, ch);
        if (p)
            typerow[(p - matrix) / 5] |= 1 << (p - matrix) % 5;
    }
    if (++typewait >= 12)
    {
        typewait = 0;
        typepos++;
    }
}
int hc_typing(void) { return typepos >= 0; }

/* ---------------------------------------------------------------- machine */
static void colours(void)
{
    for (int i = 0; i < 16; i++)
    {
        const int v = i & 8 ? 255 : 205;
        colour[i] = host.rgb(i & 2 ? v : 0, i & 4 ? v : 0, i & 1 ? v : 0);
    }
}

void hc_init(const hc_host_t *h)
{
    host = *h;
    colours();
    for (int i = 0; i < hc_noptions; i++)
        hc_optval[i] = hc_options[i].def;
}

static void setmodel(int m)
{
    s.model = m;
    tm = timings[m];
    waits = m == MP3 ? waitp3 : wait48;
    s.tape.is48 = m == M48;
    if (m == MP3)
        for (int i = 0; i < 4; i++)
            rom[i] = p3rom + i * 0x4000;
    else
    {
        rom[0] = m == M48 ? zx_rom48 : zx_rom128;
        rom[1] = zx_rom48;
        if (ownrom)
        {
            rom[0] = ownrom;
            if (ownsize >= 0x8000)
                rom[1] = ownrom + 0x4000;
        }
    }
    for (int i = 0; i < 4; i++)
        hadwait[i] = 9; /* all of it again */
}

void hc_reset(void)
{
    const uint8_t m = s.model;
    const tape_t t = s.tape;
    memset(&s, 0, sizeof(s));
    s.tape = t;
    tape_rewind(&s.tape);
    z80_init(&s.cpu);
    z80_reset(&s.cpu);
    s.cpu.read = rd;
    s.cpu.write = wr;
    s.cpu.in = in;
    s.cpu.out = out;
    s.cpu.irq_vector = 0xff;
    ay_reset(&s.ay);
    fdc_reset(&fdc);
    memset(ram, 0, sizeof(ram));
    memset(typerow, 0, sizeof(typerow));
    typepos = -1;
    dc[0] = dc[1] = area = ayclk = aysteps = 0;
    s.border = 7;
    s.tapeauto = tapedata ? 2 : 0;
    setmodel(m);
    map();
    setlevel();
}

/* the ROMs of the +3, 64K in one file or 16K in each of four */
static int needp3(void)
{
    static const char *const f[] = {"/BIOS/plus3.rom", "/BIOS/zxspectrum/plus3.rom", "/BIOS/ZX/plus3.rom"};
    uint32_t n = 0;
    for (unsigned i = 0; i < 3 && !p3rom; i++)
    {
        p3rom = host.load(f[i], &n);
        if (p3rom && n < 0x10000)
        {
            host.free(p3rom);
            p3rom = 0;
        }
    }
    return p3rom != 0;
}

static void silent(int n)
{
    while (n--)
        picture(0, 0);
}
static void boot(int m)
{
    s.model = m;
    hc_reset();
    if (!tapedata && !fdc.img)
        return;
    silent(m == M48 ? 90 : m == M128 ? 130 : 160);
    type(m == M48 ? "jPP\r" : "\r");
    while (typepos >= 0)
    {
        typestep();
        silent(1);
    }
}

/* the registers, from a snapshot: AF through a POP, so that the core unpacks the flags */
static void setaf(uint8_t a, uint8_t f)
{
    z80_t *z = &s.cpu;
    static uint8_t tiny[256];
    tiny[0] = 0xf1; /* POP AF at 0000, the stack at 0010 */
    tiny[0x10] = f, tiny[0x11] = a;
    const uint8_t *keep = z->rd_page[0];
    z->rd_page[0] = tiny;
    z->pc.w = 0;
    z->sp.w = 0x10;
    z->icount = 0;
    z80_run(z, 1);
    z->rd_page[0] = keep;
    z->icount = 0;
}

#define W(o) (d[o] | d[(o) + 1] << 8)
static int unz80(uint8_t *o, uint8_t *oe, const uint8_t *p, const uint8_t *e, int marked)
{
    while (p < e && o < oe)
    {
        if (marked && e - p >= 4 && !p[0] && p[1] == 0xed && p[2] == 0xed && !p[3])
            break;
        if (e - p >= 4 && p[0] == 0xed && p[1] == 0xed)
        {
            for (int n = p[2]; n && o < oe; n--)
                *o++ = p[3];
            p += 4;
        }
        else
            *o++ = *p++;
    }
    return o == oe;
}

static const char *z80file(const uint8_t *d, uint32_t n)
{
    if (n < 30)
        return "Not a Z80 snapshot";
    const int v1 = W(6) != 0, more = v1 ? 0 : W(30);
    if (more && n < 34u + more)
        return "Not a Z80 snapshot";
    int m = M48;
    if (!v1)
    {
        const int hw = d[34], v3 = more > 23;
        if (hw >= (v3 ? 4 : 3))
            m = M128;
        if ((hw == 7 || hw == 8 || hw == 13) && needp3())
            m = MP3;
    }
    s.model = m;
    hc_reset();
    z80_t *z = &s.cpu;
    if (v1)
    {
        static uint8_t *const at[3] = {ram[5], ram[2], ram[0]};
        if (d[12] != 0xff && d[12] & 0x20)
        { /* 48K in one piece: through PSRAM */
            uint8_t *t = host.alloc(0xc000);
            if (!t)
                return "Not enough memory";
            memset(t, 0, 0xc000);
            unz80(t, t + 0xc000, d + 30, d + n, 1);
            for (int i = 0; i < 3; i++)
                memcpy(at[i], t + i * 0x4000, 0x4000);
            host.free(t);
        }
        else
            for (int i = 0; i < 3; i++)
                if (n >= 30u + (i + 1) * 0x4000)
                    memcpy(at[i], d + 30 + i * 0x4000, 0x4000);
    }
    else
        for (uint32_t p = 32 + more; p + 3 <= n;)
        {
            const uint32_t len = W(p);
            const int page = d[p + 2];
            int b = m == M48 ? (page == 4 ? 2 : page == 5 ? 0 : page == 8 ? 5 : -1) : page >= 3 && page <= 10 ? page - 3 : -1;
            p += 3;
            const uint32_t have = len == 0xffff ? 0x4000 : len;
            if (p + have > n)
                break;
            if (b >= 0)
            {
                if (len == 0xffff)
                    memcpy(ram[b], d + p, 0x4000);
                else
                    unz80(ram[b], ram[b] + 0x4000, d + p, d + p + have, 0);
            }
            p += have;
        }
    setaf(d[0], d[1]);
    const uint8_t f1 = d[12] == 0xff ? 1 : d[12];
    z->bc.w = W(2), z->hl.w = W(4), z->sp.w = W(8), z->de.w = W(13);
    z->pc.w = v1 ? W(6) : W(32);
    z->i = d[10], z->r = d[11], z->r2 = f1 << 7 & 0x80;
    s.border = f1 >> 1 & 7;
    z->bc2.w = W(15), z->de2.w = W(17), z->hl2.w = W(19), z->af2.w = d[22] | d[21] << 8;
    z->iy.w = W(23), z->ix.w = W(25);
    z->iff1 = d[27] != 0, z->iff2 = d[28] != 0, z->im = d[29] & 3;
    if (!v1)
    {
        if (m != M48)
        {
            s.p7ffd = d[35];
            for (int i = 0; i < 16; i++)
                ay_write(&s.ay, i, d[39 + i]);
            s.ay.sel = d[38] & 15;
            if (m == MP3 && more >= 55)
                s.p1ffd = d[86];
        }
    }
    s.mic = 1;
    map();
    return 0;
}

static const char *snafile(const uint8_t *d, uint32_t n)
{
    if (n < 49179)
        return "Not an SNA snapshot";
    const int is128 = n > 49179 + 4;
    s.model = is128 ? M128 : M48;
    hc_reset();
    z80_t *z = &s.cpu;
    memcpy(ram[5], d + 27, 0x4000);
    memcpy(ram[2], d + 27 + 0x4000, 0x4000);
    if (is128)
    {
        s.p7ffd = d[49181];
        const int top = s.p7ffd & 7;
        memcpy(ram[top], d + 27 + 0x8000, 0x4000);
        uint32_t p = 49183;
        for (int b = 0; b < 8; b++)
            if (b != 5 && b != 2 && b != top && p + 0x4000 <= n)
            {
                memcpy(ram[b], d + p, 0x4000);
                p += 0x4000;
            }
    }
    else
        memcpy(ram[0], d + 27 + 0x8000, 0x4000);
    map();
    setaf(d[22], d[21]);
    z->i = d[0], z->hl2.w = W(1), z->de2.w = W(3), z->bc2.w = W(5), z->af2.w = W(7);
    z->hl.w = W(9), z->de.w = W(11), z->bc.w = W(13), z->iy.w = W(15), z->ix.w = W(17);
    z->iff1 = z->iff2 = d[19] >> 2 & 1;
    z->r = d[20], z->r2 = d[20] & 0x80, z->sp.w = W(23), z->im = d[25] & 3;
    s.border = d[26] & 7;
    if (is128)
        z->pc.w = W(49179);
    else
    { /* RETN */
        const uint16_t sp = z->sp.w;
        const uint8_t *a = map_ram[sp >> 14], *b = map_ram[(uint16_t)(sp + 1) >> 14];
        z->pc.w = (a ? a[sp & 0x3fff] : 0) | (b ? b[(sp + 1) & 0x3fff] : 0) << 8;
        z->sp.w += 2;
    }
    s.mic = 1;
    return 0;
}

static int isfile(const char *path, const char *ext)
{
    const char *p = strrchr(path, '.');
    return p && !strcasecmp(p, ext);
}

static void ownfree(void)
{
    if (ownrom)
        host.free(ownrom);
    ownrom = 0;
}

/* the computer alone */
static const char *alone(const uint8_t *data, uint32_t size)
{
    char v[64];
    const int set = hc_optval[O_MODEL];
    int m = M48;
    if (hc_runtext(data, size, "model", v, sizeof(v)))
        m = !strcmp(v, "128") ? M128 : v[0] == '3' || v[0] == '+' ? MP3 : M48;
    if (set) /* chosen in the settings: that one, with its own ROM */
        m = set - 1;
    else if (hc_runtext(data, size, "rom", v, sizeof(v)))
    {
        ownrom = host.load(v, &ownsize);
        if (!ownrom || ownsize < (m == M48 ? 0x4000u : 0x8000u))
        {
            ownfree();
            return "Its ROM is not in /BIOS/ZX";
        }
    }
    if (m == MP3 && !needp3())
        return "The +3 needs /BIOS/plus3.rom";
    boot(m);
    return 0;
}

const char *hc_start(const char *path, uint8_t *data, uint32_t size)
{
    tapedata = 0;
    fdc_insert(&fdc, 0, 0);
    ownfree();
    if (isfile(path, ".run"))
        return alone(data, size);
    if (isfile(path, ".z80"))
        return z80file(data, size);
    if (isfile(path, ".sna"))
        return snafile(data, size);
    if (isfile(path, ".dsk"))
    {
        if (!fdc_insert(&fdc, data, size))
            return "Not a DSK disc";
        if (!needp3())
            return "Discs need /BIOS/plus3.rom";
        boot(MP3);
        return 0;
    }
    /* a tape. The computer: chosen, or in its .cfg file, or in the tape */
    int m = hc_optval[O_MODEL] ? hc_optval[O_MODEL] - 1 : 0;
    if (!hc_optval[O_MODEL])
    {
        const int cfg = zx_cfg_machine(), says = cfg ? cfg : tape_model(data, size);
        m = says == 48 ? M48 : M128;
    }
    if (m == MP3 && !needp3())
        return "The +3 needs /BIOS/plus3.rom";
    tape_open(&s.tape, data, size);
    tapedata = data;
    boot(m);
    return 0;
}

void hc_stop(void)
{
    tapedata = 0;
    fdc_insert(&fdc, 0, 0);
    ownfree();
}
int hc_fps(void) { return 50; }
void hc_canvas(int *w, int *h) { *w = 320, *h = 240; }

const char *hc_insert(uint8_t *data, uint32_t size) { return fdc_insert(&fdc, data, size) ? 0 : "Not a DSK disc"; }
int hc_disk_dirty(void) { return fdc.dirty; }
void hc_disk_clean(void) { fdc.dirty = 0; }
const uint8_t *hc_disk(uint32_t *size)
{
    *size = fdc.size;
    return fdc.img;
}
int hc_disk_led(void) { return fdc.led || s.tape.playing; }

/* a tape is being listened to: more pictures than are shown */
int zx_loading(void) { return tapedata && !hc_optval[O_TAPE] && s.tape.playing && s.tapeauto == 1; }

int hc_frame(int show, int16_t *a)
{
    if (typepos >= 0)
        typestep();
    if (fdc.led)
        fdc.led--;
    if (zx_loading() && host.us)
    {
        const uint32_t t0 = host.us();
        uint32_t last = t0, one = 0;
        for (;;)
        { /* as many as fit before the next has to be there */
            const uint32_t n = host.us();
            if (n - last > one)
                one = n - last;
            last = n;
            if (n - t0 + 2 * one > 15500 || !zx_loading())
                break;
            picture(0, 0);
        }
    }
    picture(a, show);
    return nsamples;
}

uint8_t *hc_battery(uint32_t *size)
{
    (void)size;
    return 0;
}

void hc_keys(const uint8_t rows[16])
{
    uint8_t r[8];
    kempston = zx_cfg_keys(r);
    for (int i = 0; i < 8; i++)
        keyrow[i] = rows[i] | r[i];
    /* what a USB keyboard has as one key: CAPS SHIFT and another */
    static const uint8_t caps[8] = {0x30, 0x34, 0x44, 0x43, 0x42, 0x31, 0x70, 0};
    for (int i = 0; i < 6; i++)
        if (rows[8] >> i & 1)
        {
            keyrow[0] |= 1;
            keyrow[caps[i] >> 4 == 3 ? 3 : caps[i] >> 4] |= 1 << (caps[i] & 7);
        }
    if (rows[8] >> 6 & 1)
        keyrow[0] |= 1, keyrow[7] |= 1; /* BREAK */
    static const uint8_t sym[8] = {0x73, 0x72, 0x51, 0x50, 0x04, 0x63, 0x43, 0x61}; /* . , ; " / - ' = */
    for (int i = 0; i < 8; i++)
        if (rows[9] >> i & 1)
        {
            keyrow[7] |= 2;
            keyrow[sym[i] >> 4] |= 1 << (sym[i] & 7);
        }
}

void hc_pads(uint32_t p1, uint32_t p2) { (void)p1, (void)p2; /* zx_cfg_pads() */ }

int hc_state(hc_state_fn fn, void *ctx, int loading)
{
    const z80_t keep = s.cpu;
    int ok = fn(ctx, &s, sizeof(s)) && fn(ctx, ram, sizeof(ram));
    if (loading)
    {
        s.cpu.read = keep.read, s.cpu.write = keep.write, s.cpu.in = keep.in, s.cpu.out = keep.out;
        s.cpu.irq_ack = keep.irq_ack, s.cpu.irq_ack_ctx = keep.irq_ack_ctx, s.cpu.reti = keep.reti;
        s.cpu.user = keep.user, s.cpu.op_page = keep.op_page;
        if (s.model > MP3 || (s.model == MP3 && !needp3()))
            ok = 0, s.model = M48;
        if (!tapedata)
            s.tapeauto = 0, s.tape.playing = 0;
        setmodel(s.model);
        map();
        const uint8_t m = fdc.motor;
        fdc_reset(&fdc);
        fdc.motor = m;
        setlevel();
    }
    return ok;
}

/* ------------------------------------------------------------------ keys */
enum { K_1, K_2, K_3, K_4, K_5, K_6, K_7, K_8, K_9, K_0, K_Q, K_W, K_E, K_R, K_T, K_Y, K_U, K_I, K_O, K_P,
       K_A, K_S, K_D, K_F, K_G, K_H, K_J, K_K, K_L, K_ENT, K_CAPS, K_Z, K_X, K_C, K_V, K_B, K_N, K_M, K_SYM, K_SPC,
       K_DEL, K_LEFT, K_DOWN, K_UP, K_RIGHT, K_EDIT, K_BRK, K_DOT, K_COM, K_SEM, K_QUO, K_SLA, K_MIN, K_APO, K_EQ, K_COUNT };
const hc_key_t hc_keylist[] = {
    {"1", 3, 0, 0x1e}, {"2", 3, 1, 0x1f}, {"3", 3, 2, 0x20}, {"4", 3, 3, 0x21}, {"5", 3, 4, 0x22},
    {"6", 4, 4, 0x23}, {"7", 4, 3, 0x24}, {"8", 4, 2, 0x25}, {"9", 4, 1, 0x26}, {"0", 4, 0, 0x27},
    {"Q", 2, 0, 0x14}, {"W", 2, 1, 0x1a}, {"E", 2, 2, 0x08}, {"R", 2, 3, 0x15}, {"T", 2, 4, 0x17},
    {"Y", 5, 4, 0x1c}, {"U", 5, 3, 0x18}, {"I", 5, 2, 0x0c}, {"O", 5, 1, 0x12}, {"P", 5, 0, 0x13},
    {"A", 1, 0, 0x04}, {"S", 1, 1, 0x16}, {"D", 1, 2, 0x07}, {"F", 1, 3, 0x09}, {"G", 1, 4, 0x0a},
    {"H", 6, 4, 0x0b}, {"J", 6, 3, 0x0d}, {"K", 6, 2, 0x0e}, {"L", 6, 1, 0x0f}, {"Enter", 6, 0, 0x28},
    {"Caps", 0, 0, 0}, {"Z", 0, 1, 0x1d}, {"X", 0, 2, 0x1b}, {"C", 0, 3, 0x06}, {"V", 0, 4, 0x19},
    {"B", 7, 4, 0x05}, {"N", 7, 3, 0x11}, {"M", 7, 2, 0x10}, {"Sym", 7, 1, 0}, {"Space", 7, 0, 0x2c},
    {"Delete", 8, 5, 0x2a}, {"Left", 8, 1, 0x50}, {"Down", 8, 2, 0x51}, {"Up", 8, 3, 0x52}, {"Right", 8, 4, 0x4f},
    {"Edit", 8, 0, 0x2b}, {"Break", 8, 6, 0x29},
    {".", 9, 0, 0x37}, {",", 9, 1, 0x36}, {";", 9, 2, 0x33}, {"\"", 9, 3, 0x34}, {"/", 9, 4, 0x38}, {"-", 9, 5, 0x2d},
    {"'", 9, 6, 0x2f}, {"=", 9, 7, 0x2e},
};
const int hc_nkeys = K_COUNT;
const uint8_t hc_hid_shift = 0x00, hc_hid_ctrl = 0x71, hc_hid_graph = 0x71;
const uint8_t hc_osk_shift = K_CAPS, hc_osk_shift2 = K_SYM;
const uint8_t hc_osk[] = {
    K_1, K_2, K_3, K_4, K_5, K_6, K_7, K_8, K_9, K_0, K_DEL, 0xff,
    K_Q, K_W, K_E, K_R, K_T, K_Y, K_U, K_I, K_O, K_P, K_QUO, 0xff,
    K_A, K_S, K_D, K_F, K_G, K_H, K_J, K_K, K_L, K_ENT, 0xff,
    K_CAPS, K_Z, K_X, K_C, K_V, K_B, K_N, K_M, K_SYM, 0xff,
    K_SPC, K_BRK, K_LEFT, K_DOWN, K_UP, K_RIGHT, 0xff, 0xfe};

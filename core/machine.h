/*
 * What main.cpp needs of a home computer: the CPC (cpc/) or the MSX (msx/).
 */
#ifndef MACHINE_H
#define MACHINE_H
#include <stdint.h>
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif

/* what the front end gives */
typedef struct
{
    void *(*alloc)(uint32_t size); /* PSRAM: big and slow */
    void (*free)(void *p);
    /* reads a whole file into alloc()ed memory; NULL if it is not there */
    uint8_t *(*load)(const char *path, uint32_t *size);
    uint16_t (*rgb)(uint8_t r, uint8_t g, uint8_t b); /* a colour of the framebuffer */
    uint16_t *(*line)(int y);                         /* a row of the 320x240 framebuffer */
    uint32_t (*us)(void);                             /* microseconds, or NULL */
} hc_host_t;

enum /* pads */
{
    HC_UP = 1, HC_DOWN = 2, HC_LEFT = 4, HC_RIGHT = 8, HC_A = 16, HC_B = 32
};

enum { HC_SAMPLERATE = 44100, HC_MAX_SAMPLES = 1024 };

extern const char hc_name[];       /* "pico-CPC" */
extern const char hc_extensions[]; /* ".dsk .sna" */

void hc_init(const hc_host_t *host);
/* Starts the machine with this file in it. The data is alloc()ed memory and
 * stays the front end's; a disc is written to in place (hc_disk_dirty). NULL,
 * or why it could not. */
const char *hc_start(const char *path, uint8_t *data, uint32_t size);
void hc_stop(void);
void hc_reset(void);
/* Pictures per second (50 or 60) */
int hc_fps(void);
/* The computer alone, with nothing in it: small text files in the folder of the
 * games, "<name>.run", that the front end writes when they are missing. In them
 * a line per setting, model=128 or rom=/BIOS/ZX/plus2.rom. One that needs a ROM
 * of the card is only written when the ROM is there. */
typedef struct
{
    const char *name, *text, *needs; /* needs: a file, or NULL */
} hc_run_t;
extern const hc_run_t hc_runs[]; /* ends with a NULL name */
/* What a .run file says of a setting, in out (at most n bytes); 0 when nothing */
int hc_runtext(const uint8_t *data, uint32_t size, const char *key, char *out, int n);
/* Runs one picture, drawn into the framebuffer unless `draw` is 0; returns the
 * stereo samples put in `audio`. */
int hc_frame(int draw, int16_t *audio);
/* The size of the next picture: 320x240, or a taller one (280x272) */
void hc_canvas(int *w, int *h);
/* The keys held: rows of the machine's matrix, 1 = pressed */
void hc_keys(const uint8_t rows[16]);
void hc_pads(uint32_t pad1, uint32_t pad2);
/* 1 while the machine types by itself (the program being started) */
int hc_typing(void);

/* the disc in the drive */
int hc_disk_dirty(void);
void hc_disk_clean(void);
const uint8_t *hc_disk(uint32_t *size);
const char *hc_insert(uint8_t *data, uint32_t size);
int hc_disk_led(void); /* the drive's light */

/* The cartridge's battery, NULL without one */
uint8_t *hc_battery(uint32_t *size);

/* The state: calls fn for each part of it, to write or read */
typedef int (*hc_state_fn)(void *ctx, void *data, uint32_t size);
int hc_state(hc_state_fn fn, void *ctx, int loading);

/* Keys by name, for the on-screen keyboard and the pad's buttons */
typedef struct
{
    const char *name;
    uint8_t row, bit; /* row 0xff: none */
    uint8_t hid;      /* the USB keyboard's key */
} hc_key_t;
extern const hc_key_t hc_keylist[];
extern const int hc_nkeys;
extern const uint8_t hc_hid_shift, hc_hid_ctrl, hc_hid_graph; /* row << 4 | bit */
/* the on-screen keyboard: rows of key numbers, 0xff ends a row, 0xfe ends it all */
extern const uint8_t hc_osk[];
extern const uint8_t hc_osk_shift; /* the key that stays pressed */
extern const uint8_t hc_osk_shift2; /* and another, 0xfd: none */

/* choices of the settings menu, kept per game */
typedef struct
{
    const char *label, *help;
    int count;
    const char *const *names;
    int def;
    int restart; /* takes effect at a reset */
} hc_option_t;
extern const hc_option_t hc_options[];
extern const int hc_noptions;
extern int hc_optval[];

#ifdef __cplusplus
}
#endif
#endif

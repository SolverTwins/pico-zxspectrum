/* A machine on the PC: runs a file for some frames and writes pictures and sound.
 * host FILE frames outprefix [every] [script]; script: "frame:key,frame:key..." held 6 frames */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include "../core/machine.h"
#ifdef ZX
#include "../zx/padmap.h"
#endif
static uint16_t fb[320*240]; static int W=320,H=240;
static uint16_t rgb(uint8_t r, uint8_t g, uint8_t b) { return r >> 3 << 10 | g >> 3 << 5 | b >> 3; }
static uint16_t *line(int y) { return fb+y*W; }
static void *al(uint32_t n) { return malloc(n); }
static uint8_t *load(const char *p, uint32_t *n)
{
    char b[512];
    const char *root = (getenv("SD") ? getenv("SD") : "sd");
    snprintf(b, sizeof(b), "%s%s", p[0] == '/' && strncmp(p, "/BIOS", 5) == 0 ? root : "", p);
    FILE *f = fopen(b, "rb");
    if (!f) return 0;
    fseek(f, 0, SEEK_END); long s = ftell(f); rewind(f);
    uint8_t *d = malloc(s + 16); *n = fread(d, 1, s, f); fclose(f); return d;
}
static void shot(const char *pre, int k)
{
    char b[512]; snprintf(b, sizeof(b), "%s%05d.ppm", pre, k);
    FILE *f = fopen(b, "wb"); fprintf(f, "P6 %d %d 255\n",W,H);
    for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) { int v = fb[y*W+x]; uint8_t p[3] = {(v >> 10 & 31) * 255 / 31, (v >> 5 & 31) * 255 / 31, (v & 31) * 255 / 31}; fwrite(p, 1, 3, f); }
    fclose(f);
}
int main(int argc, char **argv)
{
    const hc_host_t h = {al, free, load, rgb, line, 0};
    uint32_t n; hc_init(&h);
    if (getenv("OPT")) for (char *s = strtok(strdup(getenv("OPT")), ","); s; s = strtok(0, ",")) hc_optval[atoi(s)] = atoi(strchr(s, '=') + 1);
    uint8_t *d = load(argv[1], &n);
    if (!d) return printf("no file\n"), 1;
#ifdef ZX
    char cfg[600]; snprintf(cfg, sizeof(cfg), "%s", argv[1]); strcpy(strrchr(cfg, '.'), ".cfg"); uint32_t cn; uint8_t *ct = load(cfg, &cn); if (ct) ct[cn] = 0;
    zx_cfg_load((char *)ct, hc_optval[1]);
#endif
    const char *e = hc_start(argv[1], d, n);
#ifdef ZX
    zx_cfg_auto();
#endif
    if (e) return printf("%s: %s\n", argv[1], e), 1;
    const int frames = atoi(argv[2]), every = argc > 4 ? atoi(argv[4]) : 0;
    static int16_t au[2 * HC_MAX_SAMPLES]; char b[512]; snprintf(b, sizeof(b), "%ssnd.raw", argv[3]);
    FILE *f = getenv("SND") ? fopen(b, "wb") : 0; long long tot = 0; double en = 0;
    clock_t t0 = clock();
    for (int i = 1; i <= frames; i++)
    {
        uint8_t rows[16] = {0}; uint32_t pad = 0;
        if (argc > 5) for (const char *s = argv[5]; s && *s; s = strchr(s, ',') ? strchr(s, ',') + 1 : 0)
        {
            const int at = atoi(s); const char *k = strchr(s, ':') + 1; int l = strcspn(k, ","); int hold = 6; const char *st = memchr(k, '*', l); if (st) { hold = atoi(st + 1); l = st - k; }
            if (i < at || i >= at + hold) continue;
            if (k[0] == '+') { static const char m[] = "udlrabxyLR?S"; for (int q = 1; q < l; q++) pad |= 1 << (strchr(m, k[q]) - m); continue; }
            for (int q = 0; q < hc_nkeys; q++) if ((int)strlen(hc_keylist[q].name) == l && !strncasecmp(hc_keylist[q].name, k, l)) rows[hc_keylist[q].row] |= 1 << hc_keylist[q].bit;
        }
#ifdef ZX
        zx_cfg_pads(pad, 0);
#endif
        hc_keys(rows); hc_pads(pad, 0);
        hc_canvas(&W,&H);
        const int s = hc_frame(1, au); tot += s; for (int q = 0; q < 2 * s; q++) en += (double)au[q] * au[q];
        if (f) fwrite(au, 4, s, f);
        if ((every && i % every == 0) || i == frames) shot(argv[3], i);
    }
    if (getenv("DUMP")) { extern int hc_state(hc_state_fn, void*, int); FILE *g = fopen(getenv("DUMP"), "wb"); int w(void*c, void*d, uint32_t n){ return fwrite(d,1,n,g)==n; } hc_state(w, 0, 0); fclose(g); }
    printf("%s: %d frames, %.1f samples/frame, rms %.0f, %.2f ms/frame\n", argv[1], frames, (double)tot / frames, tot ? __builtin_sqrt(en / tot / 2) : 0, (clock() - t0) * 1000.0 / CLOCKS_PER_SEC / frames);
    return 0;
}

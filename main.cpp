/*
 * pico-CPC, pico-MSX and pico-ZXSpectrum: home computers for the RP2350.
 *
 * The machine is cpc/, msx/ or zx/ (core/machine.h is all this file knows of it).
 * Games are chosen in pico_shared's file browser, from /roms/CPC, /roms/MSX or
 * /zxspectrum,
 * with their pictures. The pad plays the joystick; its other buttons are keys,
 * chosen for each game in the settings menu; SELECT shows a keyboard on the
 * screen, and a USB keyboard types as the computer's own.
 *
 * After pico-pcePlus and the arcade ports by Frank Hoedemakers.
 */
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <algorithm>

#include "pico/stdlib.h"
#include "hardware/vreg.h"
#include "hardware/watchdog.h"
#include "pico/binary_info.h"

#include "ff.h"
#include "tusb.h"

#include "FrensHelpers.h"
#if FRENS_LCD_AUTO
#include "drivers/lcd_auto/lcd_auto.h"
#include "drivers/lcd_auto/lcd_touch.h"
#endif
// pico-bootLoader attract mode may start this application with a random game from here
#ifndef HC_DIR
#define HC_DIR "/roms/" HC_FOLDER
#endif
FRENS_ATTRACT_DIRS(HC_DIR);
#include "FrensFonts.h"
#include "gamepad.h"
#include "gpio_gamepad.h"
#include "menu.h"
#include "menu_settings.h"
#include "nespad.h"
#include "settings.h"
#include "vumeter.h"
#include "wiipad.h"

#include "machine.h"
#if HC_ZX
#include "zx/padmap.h"
#include "zx/ZxPadMap.h"
#endif

#if !HSTX && !(HW_CONFIG == 7)
#error "This program needs a board with HSTX video output"
#endif

#if HSTX || FRENS_LCD
// 384 MHz at 1.35 V on every board: 8 x 48 MHz, so USB runs from PLL_SYS and
// PLL_USB is the 126 MHz HSTX clock (pico_shared's setClocksAndStartStdio).
// Fixed: the Overclock entry of the settings menu is not offered.
#define GR_CLOCKFREQ_KHZ 384000
#define GR_VOLTAGE VREG_VOLTAGE_1_35
#define GR_PICODVI 0
#else
// Waveshare RP2350-PiZero on its own (HW_CONFIG 7): PicoDVI on GPIO 32-39, no
// HSTX. 504 MHz: pico_lib/dvi clocks the TMDS link at clk_sys / 2, a standard
// 640x480 at 60 Hz. core1 encodes the picture from the framebuffer, so the
// sound board runs on core0 after each frame .
#if HC_ZX // a Spectrum has time to spare without any overclock
#define GR_CLOCKFREQ_KHZ 252000
#define GR_VOLTAGE VREG_VOLTAGE_1_20
#else
#define GR_CLOCKFREQ_KHZ 504000
#define GR_VOLTAGE VREG_VOLTAGE_1_70
#endif
#define GR_PICODVI 1
#endif


#define AUDIOBUFFERSIZE HC_AUDIO_BUFFER // a power of two: a frame of 50 Hz (882 samples), and the cushion

#define SAVEDIR GAMESAVEDIR "/" HC_FOLDER

// Output gains in Q8 (256 = unity). The board's mix peaks at about half of
// full scale; the I2S DAC drives the amplifier or headphones directly and gets
// a quarter, as in pico-galagino.
#ifndef DVI_AUDIO_GAIN_Q8
#define DVI_AUDIO_GAIN_Q8 256
#endif
#ifndef EXT_AUDIO_GAIN_Q8
#define EXT_AUDIO_GAIN_Q8 64
#endif


static char selectedRom[FF_MAX_LFN];
static bool showSettings = false, showStates = false;
static SaveStateTypes stateAction = SaveStateTypes::NONE;
static uint32_t fps = 0;
static bool skipDraw = false;
static int16_t audioBuf[2 * HC_MAX_SAMPLES];
#if HC_PADDING
static volatile uint8_t padding[HC_PADDING]; // to see how much memory is left
#endif

// ---------------------------------------------------------------------------
// Settings menu
// ---------------------------------------------------------------------------
static int8_t g_settings_visibility_hc[MOPT_COUNT] = {
    [MOPT_EXIT_GAME] = 0,
    [MOPT_RESET_GAME] = 0,
    [MOPT_REBOOT_TO_LOADER] = BOOTLOADER_BUILD,
    [MOPT_SAVE_RESTORE_STATE] = 0,
    [MOPT_SCREENMODE] = 1,
    [MOPT_SCANLINES] = 0,
    [MOPT_SCANLINE_TYPE] = HSTX,
    [MOPT_FPS_OVERLAY] = 1,
    [MOPT_AUDIO_ENABLE] = 1,
    [MOPT_FRAMESKIP] = 0,
    [MOPT_DISPLAY_MODE] = HSTX && ENABLEDVI,
    [MOPT_EXTERNAL_AUDIO] = EXT_AUDIO_IS_ENABLED,
    [MOPT_FONT_COLOR] = 1,
    [MOPT_FONT_BACK_COLOR] = 1,
    [MOPT_FRUITJAM_VUMETER] = ENABLE_VU_METER,
    [MOPT_VOLUME_CONTROL] = FRENS_VOLUME_CONTROL,
    [MOPT_DMG_PALETTE] = 0,
    [MOPT_BORDER_MODE] = 0,
    [MOPT_RAPID_FIRE_ON_A] = 1,
    [MOPT_RAPID_FIRE_ON_B] = 0,
    [MOPT_AUTO_INSERT_FDS_DISK_A] = 0,
    [MOPT_AUTO_SWAP_FDS_DISK] = 0,
    [MOPT_FDS_DISK_SWAP] = 0, // on while a game of several discs runs
    [MOPT_OVERCLOCK] = 0,     // the clock is fixed
    [MOPT_FM_AUDIO] = 0,
    [MOPT_ENTER_BOOTSEL_MODE] = 1,
    [MOPT_CONTROLLER_TEST] = 1,
    [MOPT_RECENT_GAMES] = 0,
    [MOPT_USB_DRIVE_MODE] = 0,
    [MOPT_CASSETTE] = 0,
    [MOPT_DISK] = 0,
    [MOPT_SERIAL_KEYBOARD] = 0,
    [MOPT_SPRITE_LIMIT] = 0,
    [MOPT_MENU_OVERSCAN] = 0,
    [MOPT_GENESIS_PAD] = 0,
    [MOPT_NES_PALETTE] = 0,
    [MOPT_BUTTON_LAYOUT] = 1,
};
static const uint8_t g_available_screen_modes_hc[] = {0, 0, 1, 1}; // 1:1 only: 320 dots

// ---------------------------------------------------------------------------
// The framebuffer: 320x240, or fewer and more rows for a tall picture
// ---------------------------------------------------------------------------
static int fbWidth = SCREENWIDTH; // the canvas, and its stride
static int fbHeight = SCREENHEIGHT;

static bool setCanvas(int w, int h)
{
    if (w == fbWidth && h == fbHeight)
        return false;
    // read with the other stride, the old picture would show as noise
    memset(Frens::getFrameBufferLine(0), 0, SCREENWIDTH * SCREENHEIGHT * sizeof(uint16_t));
    if (!Frens::setFrameSize(w, h))
        panic("Frens::setFrameSize(%d, %d) failed\n", w, h);
    fbWidth = w;
    fbHeight = h;
    return true;
}
static void menuCanvas() { setCanvas(SCREENWIDTH, SCREENHEIGHT); }

static inline uint16_t *fbLine(int line)
{
    return Frens::getFrameBufferLine(line);
}

static inline uint16_t rgb(uint8_t r, uint8_t g, uint8_t b)
{
#if GR_PICODVI
    return (uint16_t)(((r >> 4) << 8) | ((g >> 4) << 4) | (b >> 4)); // RGB444
#else
    return (uint16_t)(((r >> 3) << 10) | ((g >> 3) << 5) | (b >> 3));
#endif
}

// col/row in 8x8 cells of the canvas (40x30); col < 0 centres the text.
static void screenText(int col, int row, const char *s, uint16_t fg, uint16_t bg)
{
    const int cols = fbWidth / FONT_CHAR_WIDTH;
    const int len = (int)strlen(s);
    if (col < 0)
        col = (len < cols) ? (cols - len) / 2 : 0;
    for (int i = 0; i < len && col + i < cols; i++)
    {
        char c = s[i];
        if (c < FONT_FIRST_ASCII || c >= FONT_FIRST_ASCII + FONT_N_CHARS)
            c = ' ';
        for (int line = 0; line < FONT_CHAR_HEIGHT; line++)
        {
            uint16_t *dst = fbLine(row * FONT_CHAR_HEIGHT + line) + (col + i) * FONT_CHAR_WIDTH;
            // leftmost pixel in the low bit
            char slice = getcharslicefrom8x8font(c, line);
            for (int bit = 0; bit < FONT_CHAR_WIDTH; bit++, slice >>= 1)
                *dst++ = (slice & 1) ? fg : bg;
        }
    }
}


// ---------------------------------------------------------------------------
// Memory and files
// ---------------------------------------------------------------------------
static void *psramAlloc(uint32_t n) { return Frens::f_malloc(n); }
static void psramFree(void *p) { Frens::f_free(p); }

static uint8_t *loadFile(const char *path, uint32_t *size)
{
    uint8_t *d = nullptr;
    FIL *f = (FIL *)Frens::f_malloc(sizeof(FIL));
    if (f && f_open(f, path, FA_READ) == FR_OK)
    {
        const uint32_t n = f_size(f);
        d = (uint8_t *)Frens::f_malloc(n ? n : 1);
        UINT br = 0;
        if (d && (f_read(f, d, n, &br) != FR_OK || br != n))
        {
            Frens::f_free(d);
            d = nullptr;
        }
        *size = n;
        f_close(f);
    }
    Frens::f_free(f);
    return d;
}

static bool writeFile(const char *path, const void *d, uint32_t n)
{
    bool ok = false;
    f_mkdir(GAMESAVEDIR);
    f_mkdir(SAVEDIR);
    FIL *f = (FIL *)Frens::f_malloc(sizeof(FIL));
    if (f && f_open(f, path, FA_WRITE | FA_CREATE_ALWAYS) == FR_OK)
    {
        UINT bw = 0;
        ok = f_write(f, d, n, &bw) == FR_OK && bw == n;
        ok = f_close(f) == FR_OK && ok;
    }
    Frens::f_free(f);
    return ok;
}

// SAVEDIR/<file name><ext>
static void savePath(char *buf, size_t n, const char *game, const char *ext)
{
    const char *b = strrchr(game, '/');
    snprintf(buf, n, SAVEDIR "/%s%s", b ? b + 1 : game, ext);
}

static uint16_t hostRgb(uint8_t r, uint8_t g, uint8_t b) { return rgb(r, g, b); }
#if FRENS_LCD_AUTO
// With a panel, which reads the framebuffer at any moment, a line is made beside it and copied
// whole when the next one starts; not over the keyboard on the screen.
static int bandLine = -1, bandEnd = 1 << 20;
static void bandFlush()
{
    if (bandLine >= 0 && bandLine < bandEnd)
        memcpy(fbLine(bandLine), lcd_auto_band(), fbWidth * sizeof(uint16_t));
}
static uint16_t *hostLine(int y)
{
    uint16_t *band = lcd_auto_band();
    if (!band || fbWidth > 384)
        return fbLine(y);
    bandFlush();
    memcpy(band, fbLine(y), fbWidth * sizeof(uint16_t));
    bandLine = y;
    return band;
}
#else
static uint16_t *hostLine(int y) { return fbLine(y); }
#endif
static uint32_t hostUs() { return time_us_32(); }
static const hc_host_t hcHost = {psramAlloc, psramFree, loadFile, hostRgb, hostLine, hostUs};

// ---------------------------------------------------------------------------
// Options, kept for each game in SAVEDIR/<game>.opt: the machine's, and the
// keys of the pad's buttons
// ---------------------------------------------------------------------------
#define PADKEYS 5
static const char *const padKeyLabel[PADKEYS] = {"Button START", "Button X", "Button Y", "Button L", "Button R"};
static const char *const padKeyFirst[PADKEYS] = HC_PADKEYS;
static int padKey[PADKEYS]; // 0 none, n: hc_keylist[n - 1]
static const char *keyNames[96];
static MenuEmulatorOption menuOptions[MENU_MAX_EMULATOR_OPTIONS];
static int nMenuOptions;
static bool optionsChanged, optionsRestart;

static int *optionValue(int k) { return k < hc_noptions ? &hc_optval[k] : &padKey[k - hc_noptions]; }

static void defaultOptions()
{
    for (int i = 0; i < hc_noptions; i++)
        hc_optval[i] = hc_options[i].def;
    for (int i = 0; i < PADKEYS; i++)
    {
        padKey[i] = 0;
        for (int k = 0; k < hc_nkeys; k++)
            if (!strcmp(hc_keylist[k].name, padKeyFirst[i]))
                padKey[i] = k + 1;
    }
}

static void loadOptions()
{
    char path[FF_MAX_LFN + 16];
    uint32_t n = 0;
    defaultOptions();
    savePath(path, sizeof(path), selectedRom, ".opt");
    if (!Frens::fileExists(path))
        return;
    uint8_t *d = loadFile(path, &n);
    for (uint32_t i = 0; d && i < n && i < (uint32_t)nMenuOptions; i++)
        if (d[i] < menuOptions[i].count)
            *optionValue(i) = d[i];
    Frens::f_free(d);
}

static void saveOptions()
{
    char path[FF_MAX_LFN + 16];
    uint8_t d[MENU_MAX_EMULATOR_OPTIONS];
    for (int i = 0; i < nMenuOptions; i++)
        d[i] = (uint8_t)*optionValue(i);
    savePath(path, sizeof(path), selectedRom, ".opt");
    writeFile(path, d, nMenuOptions);
}

template <int K> static int optionGet() { return *optionValue(K); }
template <int K> static void optionSet(int v)
{ // for every row, in order, on SAVE
    if (*optionValue(K) != v)
    {
        *optionValue(K) = v;
        optionsChanged = true;
        if (K < hc_noptions && hc_options[K].restart)
            optionsRestart = true;
    }
    if (K == nMenuOptions - 1 && optionsChanged)
    {
        optionsChanged = false;
        saveOptions();
    }
}
static int (*const optionGets[])(void) = {optionGet<0>, optionGet<1>, optionGet<2>, optionGet<3>, optionGet<4>, optionGet<5>,
                                          optionGet<6>, optionGet<7>, optionGet<8>, optionGet<9>, optionGet<10>, optionGet<11>};
static void (*const optionSets[])(int) = {optionSet<0>, optionSet<1>, optionSet<2>, optionSet<3>, optionSet<4>, optionSet<5>,
                                          optionSet<6>, optionSet<7>, optionSet<8>, optionSet<9>, optionSet<10>, optionSet<11>};

static void buildOptions()
{
    keyNames[0] = "None";
    for (int k = 0; k < hc_nkeys; k++)
        keyNames[k + 1] = hc_keylist[k].name;
    defaultOptions();
    nMenuOptions = 0;
    for (int i = 0; i < hc_noptions; i++, nMenuOptions++)
        menuOptions[i] = {hc_options[i].label, hc_options[i].help, hc_options[i].count, hc_options[i].names, hc_options[i].def,
                          optionGets[i], optionSets[i]};
    for (int i = 0; i < PADKEYS && nMenuOptions < MENU_MAX_EMULATOR_OPTIONS; i++, nMenuOptions++)
        menuOptions[nMenuOptions] = {padKeyLabel[i], "The key it presses", hc_nkeys + 1, keyNames, padKey[i],
                                     optionGets[nMenuOptions], optionSets[nMenuOptions]};
}

// ---------------------------------------------------------------------------
// Discs: what a game writes goes to SAVEDIR/<disc>, which is used from then on
// instead of the original; and the other discs of a game, files whose name
// differs in one character ("(Disk 1)", "Side A")
// ---------------------------------------------------------------------------
#define MAXDISCS 8
static char discs[MAXDISCS][FF_MAX_LFN / 2];
static int ndiscs = 0, disc = 0;
static uint8_t *swapped = nullptr; // a disc put in by hand
static char discPath[FF_MAX_LFN];

static uint32_t batterySum = 0;

static uint32_t sumOf(const uint8_t *d, uint32_t n)
{
    uint32_t s = 5381;
    while (n--)
        s = s * 33 + *d++;
    return s;
}

static void keepDisc()
{
    char path[FF_MAX_LFN + 16];
    uint32_t n;
    if (hc_disk_dirty())
    {
        const uint8_t *d = hc_disk(&n);
        savePath(path, sizeof(path), discPath, "");
        if (writeFile(path, d, n))
            hc_disk_clean();
    }
    uint8_t *b = hc_battery(&n);
    if (b && sumOf(b, n) != batterySum)
    {
        savePath(path, sizeof(path), selectedRom, ".sav");
        if (writeFile(path, b, n))
            batterySum = sumOf(b, n);
    }
}

static void loadBattery()
{
    char path[FF_MAX_LFN + 16];
    uint32_t n, have = 0;
    uint8_t *b = hc_battery(&n);
    if (!b)
        return;
    savePath(path, sizeof(path), selectedRom, ".sav");
    if (Frens::fileExists(path))
    {
        uint8_t *d = loadFile(path, &have);
        if (d)
            memcpy(b, d, std::min(n, have));
        Frens::f_free(d);
    }
    batterySum = sumOf(b, n);
}

static bool isDisc(const char *p)
{
    const char *dot = strrchr(p, '.');
    return dot && !strcasecmp(dot, ".dsk");
}

// The disc as the game left it, over the one just loaded
static void discChanges(const char *path, uint8_t *data, uint32_t size)
{
    char p[FF_MAX_LFN + 16];
    uint32_t n = 0;
    strcpy(discPath, path);
    if (!isDisc(path))
        return;
    savePath(p, sizeof(p), path, "");
    if (!Frens::fileExists(p))
        return;
    uint8_t *d = loadFile(p, &n);
    if (d && n == size)
        memcpy(data, d, n);
    Frens::f_free(d);
}

static void findDiscs()
{
    char dir[FF_MAX_LFN];
    ndiscs = disc = 0;
    g_settings_visibility_hc[MOPT_FDS_DISK_SWAP] = 0;
    if (!isDisc(selectedRom))
        return;
    strcpy(dir, selectedRom);
    char *slash = strrchr(dir, '/');
    if (!slash)
        return;
    const char *me = selectedRom + (slash - dir) + 1;
    *(slash == dir ? slash + 1 : slash) = 0;
    DIR *d = (DIR *)Frens::f_malloc(sizeof(DIR));
    FILINFO *fi = (FILINFO *)Frens::f_malloc(sizeof(FILINFO));
    if (d && fi && f_opendir(d, dir) == FR_OK)
    {
        while (ndiscs < MAXDISCS && f_readdir(d, fi) == FR_OK && fi->fname[0])
        {
            const size_t l = strlen(fi->fname);
            if (l != strlen(me) || l >= sizeof(discs[0]))
                continue;
            int diff = 0;
            for (size_t i = 0; i < l; i++)
                if (fi->fname[i] != me[i])
                    diff += (i && (strchr("0123456789ABCDabcd", me[i]) && strchr("0123456789ABCDabcd", fi->fname[i]))) ? 1 : 9;
            if (diff > 1)
                continue;
            strcpy(discs[ndiscs++], fi->fname);
        }
        f_closedir(d);
    }
    Frens::f_free(fi);
    Frens::f_free(d);
    for (int i = 1; i < ndiscs; i++) // by name
        for (int k = i; k && strcmp(discs[k - 1], discs[k]) > 0; k--)
        {
            char t[sizeof(discs[0])];
            strcpy(t, discs[k]);
            strcpy(discs[k], discs[k - 1]);
            strcpy(discs[k - 1], t);
        }
    for (int i = 0; i < ndiscs; i++)
        if (!strcmp(discs[i], me))
            disc = i;
    if (ndiscs > 1)
        g_settings_visibility_hc[MOPT_FDS_DISK_SWAP] = 1;
}

static int discNow() { return disc; }
static int discCount() { return ndiscs; }
static void discEject() {}
static void discName(int k, char *buf, int size)
{ // the end of the name, where they differ
    char t[sizeof(discs[0])];
    strcpy(t, discs[k]);
    if (char *dot = strrchr(t, '.'))
        *dot = 0;
    const int l = strlen(t), most = std::min(size - 1, 14);
    snprintf(buf, size, "%s", l > most ? t + l - most : t);
}
static void discSwap(int k)
{
    if (k < 0 || k >= ndiscs || k == disc)
        return;
    char path[FF_MAX_LFN];
    strcpy(path, selectedRom);
    strcpy(strrchr(path, '/') + 1, discs[k]);
    keepDisc();
    uint32_t n = 0;
    uint8_t *d = loadFile(path, &n);
    if (!d)
        return;
    discChanges(path, d, n);
    if (hc_insert(d, n))
    {
        Frens::f_free(d);
        return;
    }
    Frens::f_free(swapped);
    swapped = d;
    disc = k;
}
static const MenuFdsHooks discHooks = {discNow, discCount, discSwap, discEject, "Disc", discName};

// ---------------------------------------------------------------------------
// Save states
// ---------------------------------------------------------------------------
static FIL *stateFile;
static int stateWrite(void *, void *d, uint32_t n)
{
    UINT b = 0;
    return f_write(stateFile, d, n, &b) == FR_OK && b == n;
}
static int stateRead(void *, void *d, uint32_t n)
{
    UINT b = 0;
    return f_read(stateFile, d, n, &b) == FR_OK && b == n;
}
static int doState(const char *path, bool load)
{
    static char mark[8] = {'H', 'C', 'S', HC_FOLDER[0], '1', 0, 0, 0};
    int ok = 0;
    stateFile = (FIL *)Frens::f_malloc(sizeof(FIL));
    if (stateFile && f_open(stateFile, path, load ? FA_READ : FA_WRITE | FA_CREATE_ALWAYS) == FR_OK)
    {
        if (load)
        {
            char have[8];
            ok = stateRead(nullptr, have, 8) && !memcmp(have, mark, 8) && hc_state(stateRead, nullptr, 1);
        }
        else
            ok = stateWrite(nullptr, mark, 8) && hc_state(stateWrite, nullptr, 0);
        f_close(stateFile);
    }
    Frens::f_free(stateFile);
    return ok ? 0 : -1;
}
static int saveState(const char *path) { return doState(path, false); }
static int loadState(const char *path) { return doState(path, true); }

// ---------------------------------------------------------------------------
// Audio, from pico-galagino by way of the arcade ports: a cushion in front of
// each frame's burst, refilled with silence when the sink has drained
// ---------------------------------------------------------------------------
#if I2S_AUDIO_RING_SIZE >= 4096
#define AUDIO_CUSHION 1200
#define AUDIO_TRIM_BAND 800
#else
#define AUDIO_CUSHION 512
#define AUDIO_TRIM_BAND 300
#endif
#define HSTX_CUSHION 64
#define DVI_CUSHION 1000    // PicoDVI: ~23 ms
static inline int16_t applyGain(int x, int gainQ8)
{
    int32_t v = (x * gainQ8) >> 8;
    if (v > 32767)
        v = 32767;
    else if (v < -32768)
        v = -32768;
    return (int16_t)v;
}

static inline int ringQueued()
{
#if EXT_AUDIO_IS_ENABLED
    return I2S_AUDIO_RING_SIZE - 1 - EXT_AUDIO_GET_FREE();
#else
    return 0;
#endif
}

static inline void ringPut(int16_t l, int16_t r)
{
#if EXT_AUDIO_IS_ENABLED
    EXT_AUDIO_ENQUEUE_SAMPLE(l, r);
#else
    (void)l;
    (void)r;
#endif
}


static void __noinline __not_in_flash_func(pushAudio)(const int16_t *buf, int n)
{
    const bool mute = !settings.flags.audioEnabled;

#if EXT_AUDIO_IS_ENABLED
    const bool ext = settings.flags.useExtAudio || Frens::isHeadPhoneJackConnected();
#else
    const bool ext = false;
#endif

    if (!ext)
    {
#if GR_PICODVI
        // A frame that takes longer than a displayed one is made up for by the next, which is
        // not drawn, so its sound comes up to 16 ms late: that much has to be waiting here.
        const int waiting = AUDIOBUFFERSIZE - 1 - Frens::Video::audioFreeSamples();
        if (waiting < 8)
        {
            for (int i = 0; i < DVI_CUSHION; i++)
                Frens::Video::audioPush(0, 0);
        }
        else if (waiting > DVI_CUSHION + AUDIO_TRIM_BAND)
            n--;
#else
        if (hstx_di_queue_get_level() == 0)
        {
            for (int i = 0; i < HSTX_CUSHION; i++)
                hstx_push_audio_sample(0, 0);
        }
#endif
        for (int i = 0; i < n; i++)
        {
            const int16_t l = mute ? 0 : buf[2 * i], r = mute ? 0 : buf[2 * i + 1];
#if ENABLE_VU_METER
            if (settings.flags.enableVUMeter)
                addSampleToVUMeter((int16_t)((l + r) / 2));
#endif
#if GR_PICODVI
            Frens::Video::audioPush(applyGain(l, DVI_AUDIO_GAIN_Q8), applyGain(r, DVI_AUDIO_GAIN_Q8));
#else
            hstx_push_audio_sample(applyGain(l, DVI_AUDIO_GAIN_Q8), applyGain(r, DVI_AUDIO_GAIN_Q8));
#endif
        }
        return;
    }

    // the cushion and the drift trim, see above
    const int queued = ringQueued();
    int repeat = 0;
    if (queued < AUDIO_CUSHION / 4)
    {
        for (int i = queued; i < AUDIO_CUSHION; i++)
            ringPut(0, 0);
    }
    else if (queued > AUDIO_CUSHION + AUDIO_TRIM_BAND)
    {
        n--;
    }
    else if (queued < AUDIO_CUSHION - AUDIO_TRIM_BAND)
    {
        repeat = 1;
    }

    int16_t l = 0, r = 0;
    for (int i = 0; i < n; i++)
    {
        l = mute ? 0 : buf[2 * i];
        r = mute ? 0 : buf[2 * i + 1];
#if ENABLE_VU_METER
        if (settings.flags.enableVUMeter)
            addSampleToVUMeter((int16_t)((l + r) / 2));
#endif
        ringPut(applyGain(l, EXT_AUDIO_GAIN_Q8), applyGain(r, EXT_AUDIO_GAIN_Q8));
    }
    if (repeat)
        ringPut(applyGain(l, EXT_AUDIO_GAIN_Q8), applyGain(r, EXT_AUDIO_GAIN_Q8));
}


// ---------------------------------------------------------------------------
// Input
// ---------------------------------------------------------------------------
// One GPIO port's pad in io::GamePadState button bits; see pico-outrun's
// nespadGameBits() for why the pad type is read as "SNES or not".
static uint32_t nespadGameBits(uint16_t n, uint8_t type)
{
    typedef io::GamePadState::Button B;
    uint32_t b = 0;
    if (n & (1u << 2)) b |= B::SELECT;
    if (n & (1u << 3)) b |= B::START;
    if (n & (1u << 4)) b |= B::UP;
    if (n & (1u << 5)) b |= B::DOWN;
    if (n & (1u << 6)) b |= B::LEFT;
    if (n & (1u << 7)) b |= B::RIGHT;
    if (type != NESPAD_TYPE_SNES)
    {
        if (n & (1u << 0)) b |= B::A;
        if (n & (1u << 1)) b |= B::B;
    }
    else
    {
        if (n & (1u << 0)) b |= B::B;
        if (n & (1u << 1)) b |= B::Y;
        if (n & (1u << 8)) b |= B::A;
        if (n & (1u << 9)) b |= B::X;
        if (n & (1u << 10)) b |= B::L;
        if (n & (1u << 11)) b |= B::R;
    }
    return b;
}

#if WII_PIN_SDA >= 0 and WII_PIN_SCL >= 0
static void wiipadPoll()
{
    static int frames = 0;
    if (wiipad_is_connected() || ++frames < 60)
        return;
    frames = 0;
    wiipad_begin();
}
#endif


typedef io::GamePadState::Button Btn;

// The buttons of both players; B and A by role, see the Button Layout setting:
// A is the button that fires.
static void readPads(uint16_t wii, uint32_t p[2])
{
    p[0] = p[1] = 0;
    auto add = [](uint32_t &d, uint32_t b, bool four) {
        if (four && settings.flags.snesButtonLayout)
        { // the bottom button fires, the right one is the second
            const uint32_t k = b & (Btn::A | Btn::B);
            b &= ~(uint32_t)(Btn::A | Btn::B);
            b |= (k & Btn::A ? Btn::B : 0) | (k & Btn::B ? Btn::A : 0);
        }
        d |= b;
    };
    for (int i = 0; i < 2; i++)
    {
        auto &gp = io::getCurrentGamePadState(i);
        // a USB keyboard is the computer's keyboard here, not a pad
        if (gp.isConnected() && strcmp(gp.GamePadName, "Keyboard"))
            add(p[i], gp.buttons, gp.snesFaceButtons);
    }
    p[0] |= io::readGpioGamePad();
#if NES_PIN_CLK != -1
    add(p[0], nespadGameBits(nespad_states_ext[0], nespad_padtype[0]), nespad_padtype[0] == NESPAD_TYPE_SNES);
#endif
#if NES_PIN_CLK_1 != -1
    add(p[1], nespadGameBits(nespad_states_ext[1], nespad_padtype[1]), nespad_padtype[1] == NESPAD_TYPE_SNES);
#endif
    uint32_t w = 0;
    static const int wb[10] = {Btn::A, Btn::B, Btn::SELECT, Btn::START, Btn::UP, Btn::DOWN, Btn::LEFT, Btn::RIGHT, Btn::X, Btn::Y};
    for (int i = 0; i < 10; i++)
        if (wii >> i & 1)
            w |= wb[i];
    add(p[0], w, true);
}

static uint8_t matrix[16];
static void press(int k)
{
    if (k >= 0 && hc_keylist[k].row < 16)
        matrix[hc_keylist[k].row] |= 1 << hc_keylist[k].bit;
}
static void pressCode(uint8_t c) { matrix[c >> 4] |= 1 << (c & 7); }

// The USB keyboard onto the matrix; true when F12 asks for the settings
static bool usbKeyboard()
{
    static bool held = false;
    const auto &kb = io::getCurrentKeyboardState();
    if (!kb.connected)
        return false;
    if (kb.modifier & 0x22)
        pressCode(hc_hid_shift);
    if (kb.modifier & 0x11)
        pressCode(hc_hid_ctrl);
    if (kb.modifier & 0x44)
        pressCode(hc_hid_graph);
    bool f12 = false;
    for (int i = 0; i < 6; i++)
    {
        const uint8_t h = kb.keycode[i];
        if (h == 0x45)
            f12 = true;
        if (h > 3)
            for (int k = 0; k < hc_nkeys; k++)
                if (hc_keylist[k].hid == h)
                    press(k);
    }
    const bool now = f12 && !held;
    held = f12;
    return now;
}

// ---------------------------------------------------------------------------
// The keyboard on the screen: SELECT shows it, the d-pad moves, A types, B
// keeps SHIFT down
// ---------------------------------------------------------------------------
static bool osk = false, oskShift = false, oskShift2 = false;
static int oskRow = 1, oskCol = 1, oskRepeat = 0;
static uint32_t oskPrev = ~0u;

static const uint8_t *oskLine(int r)
{
    const uint8_t *p = hc_osk;
    while (r--)
    {
        while (*p != 0xff)
            p++;
        p++;
    }
    return p;
}
static int oskCount(int r)
{
    const uint8_t *p = oskLine(r);
    int n = 0;
    while (p[n] != 0xff)
        n++;
    return n;
}
static int oskRows()
{
    int n = 0;
    while (*oskLine(n) != 0xfe)
        n++;
    return n;
}

// Where the keys are. For a finger (a calibrated touch screen) they are as big as fits.
static bool oskTouch()
{
#if FRENS_LCD_AUTO
    return Frens::lcdOutput() && lcd_auto_touch_calibrated();
#else
    return false;
#endif
}
static int oskHigh() { return oskTouch() ? (fbHeight * 5 / 8) / oskRows() : 11; }
static int oskTop() { return fbHeight - oskRows() * oskHigh() - 4; }
static int oskLeft(int r, int *extra)
{
    const uint8_t *p = oskLine(r);
    const int n = oskCount(r);
    int w = 0;
    for (int i = 0; i < n; i++)
        w += (int)strlen(hc_keylist[p[i]].name) * 8 + 6;
    *extra = oskTouch() ? (fbWidth - 6 - w) / n : 0;
    if (*extra < 0)
        *extra = 0;
    return (fbWidth - w - *extra * n) / 2 + 1;
}

static void oskInput(uint32_t p)
{
#if FRENS_LCD_AUTO
    // a finger on a key is that key chosen and A held on it
    static bool finger = false;
    int tx, ty;
    const bool touch = Frens::lcdOutput() && lcd_auto_touch_fb(&tx, &ty) && ty >= oskTop();
    if (touch && !finger)
    {
        const int r = (ty - oskTop()) / oskHigh();
        if (r < oskRows())
        {
            int extra, x = oskLeft(r, &extra);
            const uint8_t *k = oskLine(r);
            for (int i = 0; i < oskCount(r); i++)
            {
                const int wide = (int)strlen(hc_keylist[k[i]].name) * 8 + 6 + extra;
                if (tx >= x && tx < x + wide)
                {
                    oskRow = r;
                    oskCol = i;
                    finger = true;
                    oskPrev &= ~(uint32_t)Btn::A;
                }
                x += wide;
            }
        }
    }
    else if (!touch)
        finger = false;
    if (finger)
        p |= Btn::A;
#endif
    uint32_t push = p & ~oskPrev;
    const uint32_t dirs = Btn::UP | Btn::DOWN | Btn::LEFT | Btn::RIGHT;
    if (p & dirs && p == oskPrev)
    {
        if (++oskRepeat > 16)
        {
            oskRepeat = 11;
            push |= p & dirs;
        }
    }
    else
        oskRepeat = 0;
    oskPrev = p;
    const int rows = oskRows();
    const int was = oskCount(oskRow);
    if (push & Btn::UP)
        oskRow = (oskRow + rows - 1) % rows;
    if (push & Btn::DOWN)
        oskRow = (oskRow + 1) % rows;
    const int n = oskCount(oskRow);
    if (push & (Btn::UP | Btn::DOWN) && was != n)
        oskCol = (oskCol * 2 + 1) * n / (was * 2);
    if (oskCol >= n)
        oskCol = n - 1;
    if (push & Btn::LEFT)
        oskCol = (oskCol + n - 1) % n;
    if (push & Btn::RIGHT)
        oskCol = (oskCol + 1) % n;
    if (push & Btn::B)
        oskShift = !oskShift;
    const int k = oskLine(oskRow)[oskCol];
    if (push & Btn::A && k == hc_osk_shift)
        oskShift = !oskShift;
    if (push & Btn::A && k == hc_osk_shift2)
        oskShift2 = !oskShift2;
    if (oskShift)
        press(hc_osk_shift);
    if (oskShift2)
        press(hc_osk_shift2);
    if (p & Btn::A && k != hc_osk_shift && k != hc_osk_shift2)
        press(k);
}

static void oskDraw()
{
#if FRENS_LCD_AUTO
    if (lcd_auto_band())
    { // nothing draws over it there: only when it changes
        static uint32_t last, when;
        const uint32_t now = oskRow | oskCol << 8 | oskShift << 16 | (uint32_t)oskShift2 << 31 | (uint32_t)fbHeight << 17, t = Frens::Video::frameCount();
        const bool same = now == last && t - when < 30;
        last = now;
        if (same)
        {
            when = t;
            return;
        }
        when = t;
    }
#endif
    const uint16_t fg = rgb(230, 230, 230), bg = rgb(24, 24, 48), key = rgb(60, 60, 100), on = rgb(255, 200, 0), black = 0;
    const int rows = oskRows(), rh = oskHigh(), top = oskTop(), text = (rh - 9) / 2;
    for (int y = top - 2; y < fbHeight; y++)
    {
        uint16_t *d = fbLine(y);
        for (int x = 0; x < fbWidth; x++)
            d[x] = bg;
    }
    for (int r = 0; r < rows; r++)
    {
        const uint8_t *p = oskLine(r);
        const int n = oskCount(r);
        int extra, x = oskLeft(r, &extra);
        for (int i = 0; i < n; i++)
        {
            const char *s = hc_keylist[p[i]].name;
            const int l = strlen(s), wide = l * 8 + 4 + extra;
            const bool sel = r == oskRow && i == oskCol, lit = sel || (oskShift && p[i] == hc_osk_shift) || (oskShift2 && p[i] == hc_osk_shift2);
            const uint16_t b = lit ? on : key, f = lit ? black : fg;
            for (int yy = 0; yy < rh - 1; yy++)
            {
                uint16_t *d = fbLine(top + r * rh + yy) + x;
                for (int q = 0; q < wide; q++)
                    d[q] = b;
                if (yy >= text && yy < text + 8)
                    for (int c = 0; c < l; c++)
                    {
                        char slice = getcharslicefrom8x8font(s[c], yy - text);
                        for (int bit = 0; bit < 8; bit++, slice >>= 1)
                            if (slice & 1)
                                d[2 + extra / 2 + c * 8 + bit] = f;
                    }
            }
            x += wide + 2;
        }
    }
}

// ---------------------------------------------------------------------------
// Pace: a picture for each of the display's, or five for every six when the
// machine makes 50 a second: always begun as the display starts one, so the
// picture is made ahead of the beam and never tears.
// ---------------------------------------------------------------------------
static void paceFrame(bool init)
{
    static uint32_t target = 0;
    static int skipped = 0, five = 0;
    skipped = skipDraw ? skipped + 1 : 0;
    skipDraw = false;
    if (init)
    {
        target = Frens::Video::frameCount();
        return;
    }
    target++;
#if DVI_50HZ // the display makes 50 as well; a panel by itself does not
    if (Frens::lcdOutput())
#endif
    if (hc_fps() == 50 && ++five >= 5)
    {
        five = 0;
        target++;
    }
    const int32_t lag = (int32_t)(Frens::Video::frameCount() - target);
    if (lag < 0)
        while ((int32_t)(Frens::Video::frameCount() - target) < 0)
            __compiler_memory_barrier();
    else if (lag > 0)
    {
        if (lag > 2)
            target = Frens::Video::frameCount();
        skipDraw = skipped < 2;
    }
}

#if HC_ZX
// The pad of the game: <game>.cfg beside it, or RetroArch's <game>.opt
static void loadPadFile()
{
    char path[FF_MAX_LFN + 8];
    static const char *const ext[] = {".cfg", ".opt"};
    char *text = nullptr;
    for (int i = 0; i < 2 && !text; i++)
    {
        strcpy(path, selectedRom);
        char *dot = strrchr(path, '.');
        if (!dot)
            break;
        strcpy(dot, ext[i]);
        FIL *f = (FIL *)Frens::f_malloc(sizeof(FIL));
        if (f && f_open(f, path, FA_READ) == FR_OK)
        {
            const uint32_t n = std::min<uint32_t>(f_size(f), 4096);
            text = (char *)Frens::f_malloc(n + 1);
            UINT br = 0;
            if (text && f_read(f, text, n, &br) == FR_OK)
                text[br] = 0;
            else
            {
                Frens::f_free(text);
                text = nullptr;
            }
            f_close(f);
        }
        Frens::f_free(f);
    }
    zx_cfg_load(text, hc_optval[1]);
    Frens::f_free(text);
}
#endif

// ---------------------------------------------------------------------------
// The game: returns when it is left
// ---------------------------------------------------------------------------
static uint16_t wiiNow = 0;

static void toGame()
{
    int w, h;
    hc_canvas(&w, &h);
    setCanvas(w, h);
    paceFrame(true);
    oskPrev = ~0u;
}

static bool play()
{
    uint32_t prev = ~0u, frames = 0;
    bool selectUsed = true, wait = true;
    uint64_t t0 = Frens::time_us();
    int rapid = 0;
    osk = false;
    toGame();
    while (true)
    {
        paceFrame(false);
        Frens::pollHeadPhoneJack();
        nespad_read_start();
        Frens::blinkLed(hc_disk_led() ? 1 : 0);
#if FRENS_LCD_AUTO
        lcd_touch_mode(osk ? LCD_TOUCH_KEYS : LCD_TOUCH_GAME);
#endif
        nespad_read_finish();
        tuh_task();
#if WII_PIN_SDA >= 0 and WII_PIN_SCL >= 0
        wiipadPoll();
        wiiNow = wiipad_read();
#endif
        uint32_t p[2];
        readPads(wiiNow, p);
        memset(matrix, 0, sizeof(matrix));
        if (usbKeyboard())
            showSettings = true;
        const uint32_t push = p[0] & ~prev;
        if (p[0] & Btn::SELECT)
        {
            if (push & Btn::START)
                showSettings = true;
            else if (push & Btn::UP)
                showStates = true, stateAction = SaveStateTypes::LOAD;
            else if (push & Btn::DOWN)
                showStates = true, stateAction = SaveStateTypes::SAVE;
            if (p[0] & ~(uint32_t)Btn::SELECT)
                selectUsed = true;
        }
        else if (prev & Btn::SELECT)
        { // released, and nothing else was pressed with it
            if (!selectUsed && !wait)
            {
                osk = !osk;
                oskShift = oskShift2 = false;
                oskPrev = ~0u;
            }
            selectUsed = false;
        }
        if (p[0] & Btn::START && push & Btn::A)
            settings.flags.displayFrameRate = !settings.flags.displayFrameRate;
        prev = p[0];
        if (wait && !(p[0] | p[1]))
            wait = false;
        uint32_t j[2] = {0, 0};
#if HC_ZX
        uint32_t zx[2] = {0, 0};
#endif
        if (!wait && !(p[0] & Btn::SELECT))
        {
            if (osk)
                oskInput(p[0]);
            else
            {
#if HC_ZX
                { // as the game's file says, but for the buttons that the settings give another key
                    static const struct { int b, z; } m[] = {{Btn::UP, ZxPadUp}, {Btn::DOWN, ZxPadDown}, {Btn::LEFT, ZxPadLeft},
                        {Btn::RIGHT, ZxPadRight}, {Btn::A, ZxPadA}, {Btn::B, ZxPadB}, {Btn::X, ZxPadX}, {Btn::Y, ZxPadY},
                        {Btn::L, ZxPadL}, {Btn::R, ZxPadR}, {Btn::START, ZxPadStart}};
                    static const int mine[PADKEYS] = {Btn::START, Btn::X, Btn::Y, Btn::L, Btn::R};
                    for (int i = 0; i < 2; i++)
                    {
                        uint32_t q = p[i];
                        for (int k = 0; k < PADKEYS && !i; k++)
                            if (padKey[k])
                                q &= ~(uint32_t)mine[k];
                        for (auto &x : m)
                            if (q & x.b && !(x.b == Btn::A && settings.flags.rapidFireOnA && rapid & 4))
                                zx[i] |= 1u << x.z;
                    }
                }
#endif
                static const int b[PADKEYS] = {Btn::START, Btn::X, Btn::Y, Btn::L, Btn::R};
                for (int i = 0; i < PADKEYS; i++)
                    if (p[0] & b[i])
                        press(padKey[i] - 1);
            }
            static const struct { int b, h; } t[] = {{Btn::UP, HC_UP}, {Btn::DOWN, HC_DOWN}, {Btn::LEFT, HC_LEFT},
                                                          {Btn::RIGHT, HC_RIGHT}, {Btn::A, HC_A}, {Btn::B, HC_B}};
            rapid++;
            for (int i = osk ? 1 : 0; i < 2; i++)
                for (auto &x : t)
                    if (p[i] & x.b && !(x.h == HC_A && settings.flags.rapidFireOnA && rapid & 4))
                        j[i] |= x.h;
        }
#if HC_ZX
        zx_cfg_pads(zx[0], zx[1]);
#endif
        hc_keys(matrix);
        hc_pads(j[0], j[1]);

        int w, h;
        hc_canvas(&w, &h);
        setCanvas(w, h);
#if FRENS_LCD_AUTO
        bandEnd = osk ? oskTop() - 2 : 1 << 20;
#endif
        const int n = hc_frame(!skipDraw, audioBuf);
#if FRENS_LCD_AUTO
        if (lcd_auto_band())
            bandFlush();
#endif
        if (!skipDraw)
        {
            if (osk)
                oskDraw();
            if (settings.flags.displayFrameRate)
            {
                char s[4];
                snprintf(s, sizeof(s), "%02lu", (unsigned long)(fps % 100));
                screenText(1, 1, s, rgb(255, 255, 255), rgb(0, 0, 0));
            }
        }
        pushAudio(audioBuf, n);
        frames++;
        const uint64_t dt = Frens::time_us() - t0;
        if (dt >= 1000000)
        {
            fps = (uint32_t)((frames * 1000000ull + dt / 2) / dt);
            frames = 0;
            t0 += dt;
        }
        if (showSettings)
        {
            showSettings = false;
            keepDisc();
            menuCanvas();
            optionsRestart = false;
            const int r = showSettingsMenu(true);
            FrensSettings::savesettings();
            scaleMode8_7_ = Frens::applyScreenMode(settings.screenMode);
            Frens::setVolume(settings.volumeLevel);
            if (r == 3)
                return false;
            if (r == 5 || optionsRestart)
                return true;
            if (r == 4)
                showStates = true, stateAction = SaveStateTypes::NONE;
#if HC_ZX
            loadPadFile(); // "Pad plays as" may be another now
#endif
            prev = ~0u, wait = true;
            toGame();
        }
        if (showStates)
        {
            showStates = false;
            menuCanvas();
            char msg[24];
            snprintf(msg, sizeof(msg), "CRC %08lX", (unsigned long)Frens::getCrcOfLoadedRom());
            if (!showSaveStateMenu(saveState, loadState, msg, stateAction))
                return false;
            prev = ~0u, wait = true;
            toGame();
        }
    }
}

// The computer alone, in the list: see hc_run_t
static void writeRuns()
{
    FIL *f = (FIL *)Frens::f_malloc(sizeof(FIL));
    FILINFO *fi = (FILINFO *)Frens::f_malloc(sizeof(FILINFO));
    for (const hc_run_t *r = hc_runs; r->name; r++)
    {
        char path[96];
        snprintf(path, sizeof(path), HC_DIR "/%s.run", r->name);
        if (f_stat(path, fi) == FR_OK || (r->needs && f_stat(r->needs, fi) != FR_OK) || f_open(f, path, FA_WRITE | FA_CREATE_NEW) != FR_OK)
            continue;
        UINT n;
        f_write(f, r->text, (UINT)strlen(r->text), &n);
        f_close(f);
    }
    Frens::f_free(fi);
    Frens::f_free(f);
}

// pico-bootLoader hides the program on a board without PSRAM
bi_decl(bi_program_feature("requires:psram"));


int main()
{
    Frens::setOverclockLimits(GR_CLOCKFREQ_KHZ, GR_CLOCKFREQ_KHZ, GR_VOLTAGE, GR_VOLTAGE);
    Frens::setClocksAndStartStdio(GR_CLOCKFREQ_KHZ, GR_VOLTAGE);
#if HC_PADDING
    padding[0] = 1;
#endif
    printf("%s %s, %s %s, HW_CONFIG=%d\n", hc_name, SWVERSION, __DATE__, __TIME__, HW_CONFIG);

    ErrorMessage[0] = selectedRom[0] = 0;
    FrensSettings::initSettings(FrensSettings::emulators::HC_SETTINGS);
    bool fatal = !Frens::initAll(selectedRom, GR_CLOCKFREQ_KHZ, 0, 0, AUDIOBUFFERSIZE, false, true);
    if (!fatal)
    {
        f_mkdir("/roms");
        f_mkdir(HC_DIR);
        FrensSettings::loadsettings();
        if (!Frens::isPsramEnabled())
        {
            snprintf(ErrorMessage, ERRORMESSAGESIZE, "%s needs PSRAM", hc_name);
            fatal = true;
        }
    }
    g_settings_visibility = g_settings_visibility_hc;
    g_available_screen_modes = g_available_screen_modes_hc;
    if (!g_available_screen_modes[static_cast<int>(settings.screenMode)])
        settings.screenMode = ScreenMode::NOSCANLINE_1_1;
    scaleMode8_7_ = Frens::applyScreenMode(settings.screenMode);
    Frens::setVolume(settings.volumeLevel);
#if WII_PIN_SDA >= 0 and WII_PIN_SCL >= 0
    if (!wiipad_is_connected())
        wiipad_begin();
#endif
    hc_init(&hcHost);
    if (!fatal)
        writeRuns();
    buildOptions();
    menuSetFdsHooks(&discHooks);

    bool showSplash = true;
    while (true)
    {
        if (!selectedRom[0])
        {
            menuCanvas();
            menuSetEmulatorOptions(nullptr, 0);
            g_settings_visibility_hc[MOPT_FDS_DISK_SWAP] = 0;
            menu(hc_name, ErrorMessage, fatal, showSplash, hc_extensions, selectedRom);
        }
        showSplash = false;
        ErrorMessage[0] = 0;
        FILINFO *fi = (FILINFO *)Frens::f_malloc(sizeof(FILINFO));
        const uint32_t size = f_stat(selectedRom, fi) == FR_OK ? (uint32_t)fi->fsize : 0;
        Frens::f_free(fi);
        uint8_t *data = (uint8_t *)ROM_FILE_ADDR;
        if (!data || !size)
        {
            selectedRom[0] = 0;
            continue;
        }
        loadOptions();
        menuSetEmulatorOptions(menuOptions, nMenuOptions);
        findDiscs();
        discChanges(selectedRom, data, size);
        const char *why;
        do
        {
#if HC_ZX
            loadPadFile();
#endif
            why = hc_start(selectedRom, data, size);
            if (why)
                break;
#if HC_ZX
            zx_cfg_auto();
#endif
            loadBattery();
        } while (play());
        if (why)
            snprintf(ErrorMessage, ERRORMESSAGESIZE, "%s", why);
        else
            keepDisc();
        hc_stop();
        Frens::f_free(swapped);
        swapped = nullptr;
        selectedRom[0] = 0;
    }
}

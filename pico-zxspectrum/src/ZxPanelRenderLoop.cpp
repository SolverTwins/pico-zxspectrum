#include "ZxPanelRenderLoop.h"
#ifdef ZX_PANEL
#include "ZxRenderLoopCallbacks.h"
#include "PicoStaticScreen.h"
#include "ZxSpectrumAudioHdmi.h"
#include "panel/lcd_auto/lcd_auto.h"
#include "ff.h"
#include "ZxPadMap.h"
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "pico/stdlib.h"
#include "hardware/clocks.h"
#include "hardware/structs/timer.h"

#define PANEL_W 320
#define PANEL_H 240
#ifndef ZX_PANEL_FRAME_US
#define ZX_PANEL_FRAME_US 16667 // as the DVI picture of this program
#endif

static uint16_t *fb; // RGB444
static uint32_t panelHz = 63000000;
static bool panelRotate = false;

// ---- sound: a ring between the emulation and the panel's I2S driver ----
#define RING 512
static uint32_t ring[RING];
static volatile uint32_t ringIn, ringOut;

bool __not_in_flash_func(ZxPanelAudioReady)() {
  return ((ringIn - ringOut) & 0xffffffff) < RING - 1;
}
void __not_in_flash_func(ZxPanelAudioPut)(uint32_t left, uint32_t right) {
  if (!ZxPanelAudioReady()) return;
  ring[ringIn % RING] = (left << 16) | (right & 0xffff);
  __dmb();
  ringIn = ringIn + 1;
}
static uint32_t __not_in_flash_func(takeSound)(uint32_t *dst, uint32_t n) {
  uint32_t k = ringIn - ringOut;
  if (k > n) k = n;
  for (uint32_t i = 0; i < k; ++i) dst[i] = ring[(ringOut + i) % RING];
  __dmb();
  ringOut = ringOut + k;
  return k;
}

static void __not_in_flash_func(vblank)(bool) {
  lcd_auto_view(PANEL_W | PANEL_H << 16, LCD_AUTO_RGB444, false);
}

bool ZxPanelDetect() { return lcd_auto_detect(); }
bool ZxPanelActive() { return lcd_auto_on; }
zx_spectrum_audio_driver_enum_t ZxPanelAudioDefault() { return zx_spectrum_audio_driver_hdmi_index; }

static void readTouch();
void ZxPanelOptions() {
  readTouch();
  static FIL f; // not on the stack
  char line[40];
  // /volume.txt: the volume of the amplifier, set in any of the other programs
  if (f_open(&f, "/volume.txt", FA_READ) == FR_OK) {
    if (f_gets(line, sizeof line, &f)) lcd_auto_volume(atoi(line));
    f_close(&f);
  }
  if (f_open(&f, "/lcd.txt", FA_READ) != FR_OK) return;
  while (f_gets(line, sizeof line, &f)) {
    const char *v = strchr(line, '=');
    if (!v) continue;
    const int n = atoi(v + 1);
    if (!strncasecmp(line, "SPEED", 5) && n >= 5 && n <= 84) panelHz = n * 1000000u + 999999u;
    else if (!strncasecmp(line, "ROTATE", 6)) panelRotate = n == 1;
  }
  f_close(&f);
}

static void readTouch() {
  static FIL f;
  if (f_open(&f, "/touch.txt", FA_READ) != FR_OK) return;
  char line[90];
  int32_t c[6];
  int n = 0;
  if (f_gets(line, sizeof line, &f))
    for (char *p = line, *e; n < 6; p = e, ++n) {
      c[n] = strtol(p, &e, 10);
      if (e == p) break;
    }
  f_close(&f);
  if (n == 6) lcd_auto_touch_calibrate(c);
}

static volatile bool panelMenu;

// Where the keyboard is on the screen: its row of digits
static bool findKeys(int32_t &r0, int32_t &c0) {
  if (!panelMenu) return false;
  for (r0 = 0; r0 < 23; ++r0)
    for (c0 = 0; c0 < 2; ++c0) {
      const uint16_t *s = charScreen + r0 * PCS_COLS + c0 + 1;
      int i = 0;
      while (i < 9 && (s[i * 4] & 0xff) == (uint32_t)('1' + i)) ++i;
      if (i == 9) return true;
    }
  return false;
}

uint32_t ZxPanelPad() {
  static bool menuWas = false, lift = false;
  int x, y;
  if (menuWas != panelMenu) {
    menuWas = panelMenu;
    lift = true;
  }
  if (!lcd_auto_on || !lcd_auto_touch(&x, &y)) {
    lift = false;
    return 0;
  }
  if (lift) return 0;
  const bool top = y < 40, bottom = y >= 200, left = x < 56, right = x >= 264;
  if (top && left) return panelMenu ? 1u << ZxPadB : 1u << ZxPadSelect | 1u << ZxPadStart;
  int32_t r, c;
  if (findKeys(r, c)) return 0; // taps go to the keys
  if (top && right) return 1u << ZxPadSelect;
  if (bottom && right) return 1u << ZxPadStart;
  if (!panelMenu) return 0;
  const int dx = (x - 160) * 3, dy = (y - 120) * 4, ax = dx < 0 ? -dx : dx, ay = dy < 0 ? -dy : dy;
  if (ax < 150 && ay < 150) return 1u << ZxPadA;
  return 1u << (ax > ay ? (dx < 0 ? ZxPadLeft : ZxPadRight) : (dy < 0 ? ZxPadUp : ZxPadDown));
}

bool ZxPanelKeyTap(int32_t &row, int32_t &col) {
  static bool was = false;
  int x, y;
  const bool now = lcd_auto_on && lcd_auto_touch(&x, &y);
  const bool tap = now && !was;
  was = now;
  if (!tap || !findKeys(row, col)) return false;
  const int32_t c = (x / 8 - col) / 4, r = y / 8 - row;
  if (r < 0 || r >= 8 || c < 0 || c > 9) return false;
  row = r / 2;
  col = c;
  return true;
}

void ZxPanelRenderLoopInit() {
  set_sys_clock_khz(252000, true);
  sleep_ms(10);
  lcd_auto_clocks(panelHz);
}

#define X2(a) ((uint32_t)(a) | (uint32_t)(a) << 16)
static const uint32_t __not_in_flash("zxpal") pal[16] = {
  X2(0x000), X2(0x00c), X2(0xc00), X2(0xc0c), X2(0x0c0), X2(0x0cc), X2(0xcc0), X2(0xccc),
  X2(0x000), X2(0x00f), X2(0xf00), X2(0xf0f), X2(0x0f0), X2(0x0ff), X2(0xff0), X2(0xfff)
};
static const uint32_t __not_in_flash("zxpal") pair[4] = { 0, 0xffff0000, 0x0000ffff, 0xffffffff };

static __force_inline void bits(uint32_t *&d, uint32_t p, uint32_t fg, uint32_t bg) {
  const uint32_t x = fg ^ bg;
  *d++ = bg ^ (x & pair[p >> 6 & 3]);
  *d++ = bg ^ (x & pair[p >> 4 & 3]);
  *d++ = bg ^ (x & pair[p >> 2 & 3]);
  *d++ = bg ^ (x & pair[p & 3]);
}

static void __not_in_flash_func(menuRow)(uint32_t *d, uint32_t y, uint32_t frames) {
  const uint16_t *c = charScreen + (y >> 3) * PCS_COLS;
  const uint32_t m = (frames >> 5) & 1, yb = y & 7;
  for (uint32_t x = 0; x < PANEL_W / 8; ++x) {
    const uint32_t ch = c[x];
    uint32_t b = charFont[((ch & 0xff) << 3) + yb];
    if (((ch >> 8) ^ ((ch >> 9) & m)) & 1) b ^= 0xff;
    bits(d, b, X2(0xfff), 0);
  }
}

static void __not_in_flash_func(zxRow)(uint32_t *d, uint32_t y, uint32_t frames,
                                       const uint8_t *screen, const uint8_t *attr, uint32_t border) {
  const uint32_t bw = pal[border & 7];
  if (y < 24 || y >= 24 + 192) {
    for (int i = 0; i < PANEL_W / 2; ++i) *d++ = bw;
    return;
  }
  for (int i = 0; i < 16; ++i) *d++ = bw;
  const uint32_t v = y - 24, m = (frames >> 5) & 1;
  const uint8_t *s = screen + ((v & 0x7) << 8) + ((v & 0x38) << 2) + ((v & 0xc0) << 5);
  const uint8_t *a = attr + ((v >> 3) << 5);
  for (int i = 0; i < 32; ++i) {
    const uint32_t c = *a++;
    uint32_t p = *s++;
    if ((c >> 7) & m) p ^= 0xff;
    const uint32_t bg = (c >> 3) & 0xf;
    bits(d, p, pal[(c & 7) | (bg & 8)], pal[bg]);
  }
  for (int i = 0; i < 16; ++i) *d++ = bw;
}

void __not_in_flash_func(ZxPanelRenderLoop)(
    ZxSpectrum &zxSpectrum,
    volatile uint &frames,
    bool &showMenu,
    volatile bool &toggleMenu,
    ZxSpectrumMenu& picoRootWin)
{
  picoRootWin.move(0, 0, 40, 30);
  picoRootWin.setWizLayout(0, 13, 18, 40);

  fb = (uint16_t *)calloc(PANEL_W * PANEL_H, 2);
  if (!fb) panic("panel: out of memory");
  lcd_auto_config_t c = {};
  c.fb = fb;
  c.hz = panelHz;
  c.rotate = panelRotate;
  c.rate = hdmi_audio_freq();
  c.vblank = vblank;
  c.sound = takeSound;
  if (!lcd_auto_start(&c)) panic("panel: out of memory");
  lcd_auto_run();

  uint8_t *screenPtr = zxSpectrum.screenPtr();
  uint8_t *attrPtr = screenPtr + (32 * 24 * 8);
  uint32_t t0 = timer_hw->timerawl;
  while (true) {
    panelMenu = showMenu;
    for (uint32_t y = 0; y < PANEL_H; ++y) {
      // at the pace of a monitor, so that stripes in the border come out where they should
      while (timer_hw->timerawl - t0 < y * ZX_PANEL_FRAME_US / 262) tight_loop_contents();
      const uint32_t fpf = zxSpectrum.flipsPerFrame();
      const bool ringoMode = fpf > 46 && fpf < 52;
      if (ringoMode) {
        screenPtr = zxSpectrum.memPtr(y & 4 ? 7 : 5);
        attrPtr = screenPtr + (32 * 24 * 8);
      }
      else if (y == 0) {
        screenPtr = zxSpectrum.screenPtr();
        attrPtr = screenPtr + (32 * 24 * 8);
      }
      uint32_t *d = (uint32_t *)(fb + y * PANEL_W);
      if (showMenu) menuRow(d, y, frames);
      else zxRow(d, y, frames, screenPtr, attrPtr, zxSpectrum.borderColour(y));
      ZxRenderLoopCallbackLine(y);
    }
    frames++;
    if (toggleMenu) {
      showMenu = !showMenu;
      toggleMenu = false;
      ZxRenderLoopCallbackMenu(showMenu);
    }
    while (timer_hw->timerawl - t0 < ZX_PANEL_FRAME_US) tight_loop_contents();
    t0 += ZX_PANEL_FRAME_US;
  }
}
#endif

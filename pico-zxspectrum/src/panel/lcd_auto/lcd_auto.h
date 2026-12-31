// One program for HDMI (PicoDVI) and for an SPI ILI9341: at boot the panel is asked for its ID,
// and when it answers, and there is no monitor on the HDMI connector, the picture goes there, and
// the sound to an I2S amplifier. With a monitor connected the panel is switched off, unless a
// finger is on its glass while the program starts. Everything else in the program stays as it is: it draws in the same
// framebuffer, writes the same audio ring, and sees the same 60.000 Hz vertical sync.
//
// Compiled when CMake defines FRENS_LCD_AUTO (HW_CONFIG 7, Waveshare RP2350-PiZero).
// The panel layer and the frame tick are drivers/ili9341; this is a scan-out engine for a
// 16 bits per pixel framebuffer, smaller than ili9341_scan.c because these programs are short
// of SRAM: its code is about 1.5 KB and its buffers are allocated only when there is a panel.
#ifndef LCD_AUTO_H
#define LCD_AUTO_H
#include <stdint.h>
#include <stdbool.h>
#ifdef __cplusplus
extern "C" {
#endif

// Wiring (2.8" ILI9341 module and MAX98357A or the like), overridable from CMake
#ifndef LCD_AUTO_SPI
#define LCD_AUTO_SPI spi0
#define LCD_AUTO_MISO 16
#define LCD_AUTO_CS 17
#define LCD_AUTO_SCK 18
#define LCD_AUTO_MOSI 19
#define LCD_AUTO_DC 20
#define LCD_AUTO_RST 21
#define LCD_AUTO_BL 22
#endif
// The panel's touch controller (XPT2046) on the same bus; optional. Without its T_IRQ wire it is
// never touched.
#ifndef LCD_AUTO_T_CS
#define LCD_AUTO_T_CS 23
#define LCD_AUTO_T_IRQ 24
#endif
// The clock of the monitor's EDID: up when a monitor is connected
#ifndef LCD_AUTO_HDMI_SCL
#define LCD_AUTO_HDMI_SCL 45
#endif
// POWMAN scratch register that remembers the finger; pico-bootLoader uses 0 to 5
#ifndef LCD_AUTO_SCRATCH
#define LCD_AUTO_SCRATCH 7
#endif
#ifndef LCD_AUTO_I2S_DIN
#define LCD_AUTO_I2S_DIN 25
#define LCD_AUTO_I2S_BCLK 26 // LRC is the pin after it
#define LCD_AUTO_I2S_PIO pio0 // PicoDVI's, which is free when there is a panel
#endif

extern bool lcd_auto_on; // the panel answered

// Reset the panel and read its ID by hand (about 60 ms without a panel, 12 ms with one).
// The answer is kept in lcd_auto_on: false also when there is a panel and a monitor.
bool lcd_auto_detect(void);
// clk_peri from clk_sys, for an SPI clock of up to hz; call it before other SPI devices start.
void lcd_auto_clocks(uint32_t hz);

typedef struct
{
    const uint16_t *fb;
    uint32_t hz;       // SPI clock
    bool rotate;       // turned by 180 degrees
    uint32_t rate;     // sound, Hz
    // vertical sync, twice a frame: true at its start, false at its end. RAM.
    void (*vblank)(bool start);
    // up to n samples (left in the upper half) into dst, returns how many. RAM.
    uint32_t (*sound)(uint32_t *dst, uint32_t n);
} lcd_auto_config_t;
// Core0: bring the panel up and allocate the buffers. False: not enough memory.
bool lcd_auto_start(const lcd_auto_config_t *c);
// The volume of the I2S amplifier in the steps of pico_shared's Volume setting: dB, 16 is the
// sound as it comes, 23 the most, -63 silence. Any time, any core.
void lcd_auto_volume(int level);

// Core1: start the tick, the sound and the scan-out; all of it runs in interrupts of the core
// that calls this.
void lcd_auto_run(void);
// The framebuffer's layout: width | height << 16, its pixels, and 8:7 pixels (columns 34..285
// over 288 of the 320). Takes effect at the next frame; cheap when nothing changed. RAM.
enum { LCD_AUTO_RGB444, LCD_AUTO_RGB555, LCD_AUTO_RGB565 };
void lcd_auto_view(uint32_t size, int format, bool wide87);
void lcd_auto_rotate(bool on);  // turned by 180 degrees, also while it runs
uint32_t lcd_auto_frames(void); // frames sent

// HDMI reads a row just after it was drawn. The panel is sent a column at a time, at any moment,
// so a band of rows drawn straight into the framebuffer, layer by layer, would now and then show
// half drawn. With a panel a program draws the band here, 384x16 pixels, and copies whole rows;
// NULL with HDMI: draw straight into the framebuffer.
extern uint16_t *lcd_auto_band_buffer;
static inline uint16_t *lcd_auto_band(void) { return lcd_auto_band_buffer; }

// Touch. The raw position, 0..4095 each way as the controller gives it; false: no finger.
bool lcd_auto_touch_raw(int *u, int *v);
// In pixels of the 320x240 screen; false without a finger or before lcd_auto_touch_calibrate().
bool lcd_auto_touch(int *x, int *y);
// x = (c[0] * u + c[1] * v + c[2]) >> 16, y = (c[3] * u + c[4] * v + c[5]) >> 16, for a screen
// that is not turned. NULL: not calibrated.
void lcd_auto_touch_calibrate(const int32_t c[6]);
// The same in pixels of the framebuffer; false also beside the picture
bool lcd_auto_touch_fb(int *x, int *y);
bool lcd_auto_touch_calibrated(void);
bool lcd_auto_turned(void); // by lcd_auto_rotate()

#ifdef __cplusplus
}
#endif
#endif

// See lcd_auto.h.
//
// The panel is written column by column of the landscape picture, in the direction it refreshes
// itself, and every frame starts where the refresh cannot cross it (see ili9341_scan.c, which
// explains the sums). Interrupts, all on the core that called lcd_auto_run():
//   DMA_IRQ_0        a block of columns or of sound went out
//   TIMER1 alarm 1   the moment to start a frame came; a step of setting the panel up again
//   TIMER1 alarm 0   the 60 Hz tick (ili9341_tick.c)
#include "lcd_auto.h"
bool lcd_auto_on;
uint16_t *lcd_auto_band_buffer;
#if FRENS_LCD_AUTO
// before the headers: with -Os their small functions would stay out of line, in flash
#pragma GCC optimize("O2")
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "pico/stdlib.h"
#include "hardware/clocks.h"
#include "hardware/dma.h"
#include "hardware/irq.h"
#include "hardware/pio.h"
#include "hardware/spi.h"
#include "hardware/structs/timer.h"
#include "hardware/structs/powman.h"
#include "hardware/structs/sio.h"
#include "../ili9341/ili9341.h"
#include "../ili9341/ili9341_tick.h"
#include "lcd_auto_i2s.pio.h"

#define COLS 8      // columns in a block
#define SAMPLES 64  // samples in a block of sound
#define VBLANK_US 1430
#define ALARM 1
#define BLEND 0x8000

typedef struct
{
    uint16_t px[2][COLS * 240];
    uint16_t col[320]; // framebuffer column for each page sent; BLEND: mixed with the next one
    uint16_t row[240];
    uint32_t snd[2][SAMPLES];
} buffers_t;

static buffers_t *b;
static lcd_auto_config_t cfg;
static int ch_px, ch_snd[2];
static uint32_t ctrl_px;
static volatile uint32_t want_size;
static volatile uint8_t want_mode; // LCD_AUTO_RGB..., bit 2: 8:7
static uint32_t now_size, frames;
static uint8_t now_mode, playing, step;
static bool wipe, straight, recovering, turned;
static volatile bool want_turned;
static uint16_t pages, height, page0, top; // the picture on the panel
// The part of it that is sent. Most games leave black borders in a 320x240 framebuffer, and a
// frame without them goes out in 15 ms instead of 20.
typedef struct { uint16_t p0, p1, r0, r1; } box_t;
static box_t now_box, last_box;
static uint16_t rows; // in a page being sent
static uint16_t next_page, count[2], touch_div;
static uint32_t last_start, wait_from, checks;
static uint32_t gap_us, page_ns;
static volatile uint32_t touch_now; // bit 31 a finger, bits 12-23 and 0-11 where
static uint8_t touch_lost;
static int32_t touch_cal[6];
static bool touch_ok;
static const ili9341_info_t *in; // kept here: ili9341_get_info() is in flash

// ---- before anything else: is there a panel? ----
static void bb_out(uint8_t v)
{
    for (int i = 7; i >= 0; i--)
    {
        gpio_put(LCD_AUTO_MOSI, (v >> i) & 1);
        busy_wait_us(1);
        gpio_put(LCD_AUTO_SCK, 1);
        busy_wait_us(1);
        gpio_put(LCD_AUTO_SCK, 0);
    }
}

static uint32_t bb_read(uint8_t command, int bits)
{
    gpio_put(LCD_AUTO_CS, 0);
    gpio_put(LCD_AUTO_DC, 0);
    bb_out(command);
    gpio_put(LCD_AUTO_DC, 1);
    uint32_t v = 0;
    for (int i = 0; i < bits; i++)
    {
        busy_wait_us(1);
        gpio_put(LCD_AUTO_SCK, 1);
        busy_wait_us(1);
        v = v << 1 | gpio_get(LCD_AUTO_MISO);
        gpio_put(LCD_AUTO_SCK, 0);
    }
    gpio_put(LCD_AUTO_CS, 1);
    busy_wait_us(10);
    return v;
}

static bool ask(void)
{
    int good = 0;
    for (int t = 0; t < 3; t++)
    {
        const uint32_t v = bb_read(0xD3, 32);
        // some modules answer a few bits early or late
        for (int s = 0; s < 16; s++)
            if (((v >> s) & 0xffff) == 0x9341)
            {
                good++;
                break;
            }
    }
    if (good >= 2)
        return true;
    // Many modules carry a compatible chip that leaves D3 without an answer and does all the
    // rest. After a reset they say 08 to 0A (display power mode), against a pull-down as well
    // as against a pull-up, which a pin with nothing on it cannot do.
    int same = 0;
    for (int t = 0; t < 6; t++)
    {
        gpio_set_pulls(LCD_AUTO_MISO, t & 1, !(t & 1));
        busy_wait_us(20);
        same += bb_read(0x0A, 8) == 0x08;
    }
    gpio_pull_down(LCD_AUTO_MISO);
    return same == 6;
}

// Is something plugged into the HDMI connector? The board leaves the hot plug pin open, but a
// monitor holds the clock of its EDID up (47 K to the 5 V that it gets from here), also when it
// is switched off. Pulled down and let go, the wire comes back up with a monitor, and with
// nothing there it stays down: 3.29 V against 0.03 V on a real board. The EDID itself cannot be
// asked for: with 2.2 K in series the board cannot pull the wires low enough.
static bool monitor(void)
{
    int up = 0;
    gpio_init(LCD_AUTO_HDMI_SCL);
    gpio_disable_pulls(LCD_AUTO_HDMI_SCL);
    for (int i = 0; i < 3; i++)
    {
        gpio_set_dir(LCD_AUTO_HDMI_SCL, GPIO_OUT); // 0
        busy_wait_us(50);
        gpio_set_dir(LCD_AUTO_HDMI_SCL, GPIO_IN);
        busy_wait_us(400);
        up += gpio_get(LCD_AUTO_HDMI_SCL);
    }
    gpio_deinit(LCD_AUTO_HDMI_SCL);
    return up == 3;
}

// A finger on the glass while it starts asks for the panel although there is a monitor. It is
// remembered until the power goes, for the programs that are started after this one.
#define PANEL_WORD 0x4C434431 // "LCD1"
static bool panel_wanted(void)
{
    if (powman_hw->scratch[LCD_AUTO_SCRATCH] == PANEL_WORD)
        return true;
    gpio_init(LCD_AUTO_T_IRQ);
    gpio_pull_up(LCD_AUTO_T_IRQ);
    int down = 0;
    for (int i = 0; i < 5; i++)
    {
        busy_wait_us(1000);
        down += !gpio_get(LCD_AUTO_T_IRQ);
    }
    if (down < 5)
        return false;
    powman_hw->scratch[LCD_AUTO_SCRATCH] = PANEL_WORD;
    return true;
}

// The picture goes to the monitor: the panel's light off, and a black picture for those who
// have LED at 3V3, where it cannot be switched off. The pins stay driven.
static void panel_off(void)
{
    gpio_init(LCD_AUTO_BL);
    gpio_put(LCD_AUTO_BL, 0);
    gpio_set_dir(LCD_AUTO_BL, GPIO_OUT);
    static const uint8_t go[] = {0x11, 0x2C};
    for (int i = 0; i < 2; i++)
    {
        gpio_put(LCD_AUTO_CS, 0);
        gpio_put(LCD_AUTO_DC, 0);
        bb_out(go[i]);
        gpio_put(LCD_AUTO_DC, 1);
        if (go[i] == 0x2C)
            break;
        gpio_put(LCD_AUTO_CS, 1);
        busy_wait_us(10000);
    }
    // after a reset the window is the whole panel, and a pixel has 18 bits in three bytes
    gpio_put(LCD_AUTO_MOSI, 0);
    for (uint32_t n = 240 * 320 * 24; n; n--)
    {
        sio_hw->gpio_set = 1u << LCD_AUTO_SCK;
        __asm volatile("nop\nnop\nnop\nnop");
        sio_hw->gpio_clr = 1u << LCD_AUTO_SCK;
        __asm volatile("nop\nnop");
    }
    gpio_put(LCD_AUTO_CS, 1);
    busy_wait_us(5);
    gpio_put(LCD_AUTO_CS, 0);
    gpio_put(LCD_AUTO_DC, 0);
    bb_out(0x29);
    gpio_put(LCD_AUTO_CS, 1);
}

bool lcd_auto_detect(void)
{
    static const uint8_t out[] = {LCD_AUTO_CS, LCD_AUTO_SCK, LCD_AUTO_MOSI, LCD_AUTO_DC, LCD_AUTO_RST, LCD_AUTO_T_CS};
    for (unsigned i = 0; i < sizeof out; i++)
    {
        gpio_init(out[i]);
        gpio_put(out[i], out[i] != LCD_AUTO_SCK);
        gpio_set_dir(out[i], GPIO_OUT);
    }
    gpio_init(LCD_AUTO_MISO);
    gpio_pull_down(LCD_AUTO_MISO);
    busy_wait_us(1000);
    gpio_put(LCD_AUTO_RST, 0);
    busy_wait_us(1000);
    gpio_put(LCD_AUTO_RST, 1); // and it stays driven: the module need not have a pull-up
    busy_wait_us(10000);
    lcd_auto_on = ask();
    if (!lcd_auto_on)
    {
        busy_wait_us(50000);
        lcd_auto_on = ask();
    }
    if (!lcd_auto_on)
        for (unsigned i = 0; i < sizeof out; i++)
            gpio_deinit(out[i]);
    else if (monitor() && !panel_wanted())
    {
        printf("LCD: there is a monitor, the panel stays off\n");
        panel_off();
        lcd_auto_on = false;
    }
    return lcd_auto_on;
}

void lcd_auto_clocks(uint32_t hz)
{
    // The SDK leaves clk_peri at 48 MHz. The SPI needs an even divisor of it.
    const uint32_t sys = clock_get_hz(clk_sys);
    uint32_t best = 1, rate = 0;
    for (uint32_t d = 1; d <= 3; d++)
    {
        const uint32_t p = sys / d;
        if (p > 260000000)
            continue;
        uint32_t n = (p + hz - 1) / hz;
        n = n < 2 ? 2 : (n + 1) & ~1u;
        if (p / n > rate)
        {
            rate = p / n;
            best = d;
        }
    }
    clock_configure_int_divider(clk_peri, 0, CLOCKS_CLK_PERI_CTRL_AUXSRC_VALUE_CLK_SYS, sys, best);
#if defined(uart_default) && LIB_PICO_STDIO_UART
    uart_set_baudrate(uart_default, PICO_DEFAULT_UART_BAUD_RATE);
#endif
}

// ---- pixels (RAM) ----
static __force_inline uint32_t to565(uint32_t p, int format) // two pixels at a time
{
    if (format == LCD_AUTO_RGB565)
        return p;
    if (format == LCD_AUTO_RGB555)
        return (p & 0x7FE07FE0) << 1 | (p & 0x001F001F);
    return (p & 0x0F000F00) << 4 | (p & 0x08000800) | (p & 0x00F000F0) << 3 | (p & 0x00C000C0) >> 1 |
           (p & 0x000F000F) << 1 | (p & 0x00080008) >> 3;
}
static __force_inline uint32_t mix(uint32_t p, uint32_t q)
{
    return (p & q) + (((p ^ q) & 0xF7DE) >> 1);
}

static __force_inline void fill_straight(uint16_t *out, uint32_t p, uint32_t n, int format)
{
    const uint32_t w = now_size & 0xFFFF, h = rows;
    for (uint32_t y = 0; y < h; y++)
    {
        const uint32_t *s = (const uint32_t *)(cfg.fb + b->row[now_box.r0 + y] * w + p);
        uint16_t *o = out + y;
        for (uint32_t i = 0; i < n; i += 2, o += 2 * h)
        {
            const uint32_t v = to565(*s++, format);
            o[0] = (uint16_t)v;
            if (i + 1 < n)
                o[h] = (uint16_t)(v >> 16);
        }
    }
}

static __force_inline void fill_mapped(uint16_t *out, uint32_t p, uint32_t n, int format)
{
    const uint32_t w = now_size & 0xFFFF, h = rows;
    const uint16_t *map = b->col + p;
    for (uint32_t y = 0; y < h; y++)
    {
        const uint32_t r = b->row[now_box.r0 + y];
        const uint16_t *s = cfg.fb + (r & ~BLEND) * w;
        uint16_t *o = out + y;
        for (uint32_t i = 0; i < n; i++, o += h)
        {
            const uint32_t c = map[i] & ~BLEND, two = map[i] & BLEND;
            uint32_t v = to565(s[c], format);
            if (two)
                v = mix(v, to565(s[c + 1], format));
            if (r & BLEND)
            {
                uint32_t u = to565(s[c + w], format);
                if (two)
                    u = mix(u, to565(s[c + w + 1], format));
                v = mix(v, u);
            }
            *o = (uint16_t)v;
        }
    }
}

// The next block into buffer i
static void __not_in_flash_func(fill)(int i)
{
    uint32_t n = now_box.p1 - next_page;
    if (n > COLS)
        n = COLS;
    count[i] = (uint16_t)n;
    if (!n)
        return;
    uint16_t *out = b->px[i];
    const uint32_t p = next_page;
    next_page = (uint16_t)(p + n);
    if (wipe)
    {
        volatile uint32_t *z = (volatile uint32_t *)out; // volatile: or it becomes memset(), in flash
        for (uint32_t k = n * rows / 2; k; k--)
            *z++ = 0;
        return;
    }
    switch (now_mode & 3) // a loop of its own for each kind of pixels
    {
    case LCD_AUTO_RGB444:
        if (straight)
            fill_straight(out, p, n, LCD_AUTO_RGB444);
        else
            fill_mapped(out, p, n, LCD_AUTO_RGB444);
        break;
#if LCD_AUTO_WITH_RGB565
    case LCD_AUTO_RGB565:
        if (straight)
            fill_straight(out, p, n, LCD_AUTO_RGB565);
        else
            fill_mapped(out, p, n, LCD_AUTO_RGB565);
        break;
#endif
    default:
        if (straight)
            fill_straight(out, p, n, LCD_AUTO_RGB555);
        else
            fill_mapped(out, p, n, LCD_AUTO_RGB555);
    }
}

static __force_inline void send(int i)
{
    dma_channel_hw_t *c = &dma_hw->ch[ch_px];
    c->read_addr = (uint32_t)b->px[i];
    c->transfer_count = count[i] * rows;
    c->ctrl_trig = ctrl_px;
}

// out positions 0..n-1 over src columns (or rows) first..first+len-1
static void __not_in_flash_func(make_map)(uint16_t *m, uint32_t n, uint32_t first, uint32_t len, bool back)
{
    for (uint32_t i = 0; i < n; i++)
    {
        const uint32_t c = i * len / n, d = (i + 1) * len / n;
        m[back ? n - 1 - i : i] = (uint16_t)((first + c) | (d - c > 1 ? BLEND : 0));
    }
}

static void __not_in_flash_func(new_view)(void)
{
    now_size = want_size;
    now_mode = want_mode;
    const uint32_t w = now_size & 0xFFFF, h = now_size >> 16;
    uint32_t ow = w < 320 ? w : 320, first = 0, len = w;
    const uint32_t oh = h < 240 ? h : 240;
    if ((now_mode & 4) && w == 320 && h == 240)
    {
        ow = 288;
        first = 34;
        len = 252;
    }
    make_map(b->col, ow, first, len, turned);
    make_map(b->row, oh, 0, h, false); // the panel turns the rows itself
    straight = ow == len && !turned && oh == h;
    pages = (uint16_t)ow;
    height = (uint16_t)oh;
    page0 = (uint16_t)((320 - ow) / 2);
    top = (uint16_t)((240 - oh) / 2);
}

// Is the framebuffer black there? Pages p0..p1-1, rows r0..r1-1 of the picture.
static bool __not_in_flash_func(black)(uint32_t p0, uint32_t p1, uint32_t r0, uint32_t r1)
{
    const uint32_t w = now_size & 0xFFFF;
    // the maps only go up or only down: the columns between the two ends
    uint32_t c0 = b->col[p0] & ~BLEND, c1 = b->col[p1 - 1] & ~BLEND;
    if (c0 > c1)
    {
        const uint32_t t = c0;
        c0 = c1;
        c1 = t;
    }
    c1 += b->col[p1 - 1] & BLEND ? 1 : 0;
    for (uint32_t y = r0; y < r1; y++)
    {
        const uint16_t *s = cfg.fb + (b->row[y] & ~BLEND) * w;
        const uint16_t *a = s + c0, *z = s + c1 + 1;
        uint32_t any = 0;
        if ((uint32_t)a & 2)
            any = *a++;
        for (; a + 1 < z; a += 2)
            any |= *(const uint32_t *)a;
        if (a < z)
            any |= *a;
        if (any)
            return false;
    }
    return true;
}

// The part with a picture, looking for borders of up to 64 pages and 24 rows
static box_t __not_in_flash_func(find_box)(void)
{
    box_t x = {0, pages, 0, height};
    if (pages < 160 || height < 120)
        return x;
    while (x.r0 < 24 && black(0, pages, x.r0, x.r0 + 4))
        x.r0 += 4;
    while (x.r1 > height - 24 && black(0, pages, x.r1 - 4, x.r1))
        x.r1 -= 4;
    if (x.r0 >= 24 && x.r1 <= height - 24) // most likely all black: no need to look further
        return x;
    while (x.p0 < 64 && black(x.p0, x.p0 + 8, x.r0, x.r1))
        x.p0 += 8;
    while (x.p1 > pages - 64 && black(x.p1 - 8, x.p1, x.r0, x.r1))
        x.p1 -= 8;
    return x;
}

static __force_inline void alarm_in(uint32_t us)
{
    const uint32_t t = timer1_hw->timerawl + us;
    timer1_hw->alarm[ALARM] = t;
    if ((int32_t)(t - timer1_hw->timerawl) <= 0)
        hw_set_bits(&timer1_hw->intf, 1u << ALARM);
}

// Panel lines to wait until the frame can start; 0 = now
static uint32_t __not_in_flash_func(lines_to_wait)(uint32_t first, uint32_t n_pages, uint32_t h)
{
    const int line = ili9341_get_scanline(NULL);
    if (line < 0)
        return 0;
    const int n = in->lines, tl = (int)in->line_ns, tp = (int)(page_ns * h / 240), margin = 4;
    int d = line - in->vbp - (int)first;
    while (d < 0)
        d += n;
    int from = margin, to = n - margin;
    const int gain = (int)n_pages * (tp > tl ? tp - tl : tl - tp) / tl;
    if (tp > tl)
        to -= gain;
    else
        from += gain;
    if (to <= from) // too slow for the panel at any moment: just behind the refresh is best
        to = from + 4;
    if (d >= from && d <= to)
        return 0;
    return (uint32_t)(d < from ? from - d : n - d + from);
}

// The XPT2046, between two frames: about 75 us, and only with a finger on the glass (T_IRQ low).
static void __not_in_flash_func(read_touch)(void)
{
    if (gpio_get(LCD_AUTO_T_IRQ))
    {
        if (touch_lost < 3 && ++touch_lost == 3)
            touch_now = 0;
        return;
    }
    // Z1, Z2, then X and Y three times each; the last one lets the controller sleep
    static const uint8_t __not_in_flash("touch") ask_xy[17] = {0xB1, 0, 0xC1, 0, 0xD1, 0, 0x91, 0, 0xD1, 0, 0x91, 0, 0xD1, 0, 0x90, 0, 0};
    uint8_t io[17];
    spi_hw_t *hw = spi_get_hw(LCD_AUTO_SPI);
    hw->cr1 = 0;
    hw->cpsr = 2 * ((touch_div + 1) / 2);
    hw->cr0 = 7; // 8 bits, mode 0
    hw->cr1 = SPI_SSPCR1_SSE_BITS;
    gpio_put(LCD_AUTO_T_CS, 0);
    for (int i = 0; i < 17; i++)
    {
        hw->dr = ask_xy[i];
        while (!(hw->sr & SPI_SSPSR_RNE_BITS))
            ;
        io[i] = (uint8_t)hw->dr;
    }
    gpio_put(LCD_AUTO_T_CS, 1);
    ili9341_bus_restore();
    int v[8];
    for (int i = 0; i < 8; i++)
        v[i] = (io[2 * i + 1] << 8 | io[2 * i + 2]) >> 3 & 0xFFF;
    if (v[0] + 4095 - v[1] < 300) // hardly pressed: the position is not to be trusted
        return;
    // the middle one of three
    const int *p = v + 2;
    int m[2];
    for (int k = 0; k < 2; k++, p++)
    {
        const int a = p[0], c = p[2], d = p[4];
        const int lo = a < c ? a : c, hi = a < c ? c : a;
        m[k] = d < lo ? lo : d > hi ? hi : d;
    }
    touch_lost = 0;
    touch_now = 1u << 31 | (uint32_t)m[0] << 12 | (uint32_t)m[1];
}

static void __not_in_flash_func(try_start)(void)
{
    const uint32_t t = timer1_hw->timerawl;
    if (!want_size) // no tick yet
    {
        alarm_in(1000);
        return;
    }
    if (t - last_start < gap_us)
    {
        alarm_in(gap_us - (t - last_start));
        return;
    }
    // a dip in the supply can reset the panel while the board runs on: it is then lit white
    if (!recovering && ++checks >= 64)
    {
        checks = 0;
        if (!ili9341_panel_ok(NULL))
        {
            recovering = true;
            step = 0;
        }
    }
    if (recovering)
    {
        const int32_t us = ili9341_recover_step(step++);
        if (us >= 0)
        {
            alarm_in((uint32_t)us + 1);
            return;
        }
        recovering = false;
        turned = false; // as the recovery leaves it
        now_mode = 0xFF;
    }
    if (want_size != now_size || want_mode != now_mode || want_turned != turned)
    {
        if (want_turned != turned)
        {
            turned = want_turned;
            const uint8_t madctl = turned ? 0x48 : 0x08; // MX, BGR
            ili9341_command(0x36, &madctl, 1);
        }
        new_view();
        wipe = true;
    }
    box_t box = {0, 320, 0, 240};
    uint32_t p0 = 0, r0 = 0;
    if (!wipe)
    {
        box = find_box();
        const box_t need = box;
        // and what the last frame had there, which may have to turn black
        if (last_box.p0 < box.p0)
            box.p0 = last_box.p0;
        if (last_box.p1 > box.p1)
            box.p1 = last_box.p1;
        if (last_box.r0 < box.r0)
            box.r0 = last_box.r0;
        if (last_box.r1 > box.r1)
            box.r1 = last_box.r1;
        now_box = need;
        p0 = page0 + box.p0;
        r0 = top + box.r0;
    }
    const uint32_t n_pages = box.p1 - box.p0, n_rows = box.r1 - box.r0;
    const uint32_t wait = lines_to_wait(p0, n_pages, n_rows);
    if (wait && t - wait_from < 40000)
    {
        alarm_in(wait * in->line_ns / 1000 + 1);
        return;
    }
    read_touch();
    last_start = t;
    last_box = now_box; // the borders that this frame leaves
    now_box = box;
    rows = (uint16_t)n_rows;
    next_page = box.p0;
    ili9341_begin_window((uint16_t)p0, (uint16_t)(p0 + n_pages - 1), (uint16_t)r0, (uint16_t)(r0 + n_rows - 1));
    playing = 0;
    fill(0);
    send(0);
    fill(1);
}

// The volume of the amplifier: 4096 is the sound as it comes.
static volatile int32_t gain = 4096;

void lcd_auto_volume(int level)
{
    float g = level <= -63 ? 0.0f : 4096.0f;
    for (int i = 16; i < level && i < 23; i++) // a dB at a time: powf() costs a kilobyte of RAM
        g *= 1.1220185f;
    for (int i = 16; i > level && i > -63; i--)
        g *= 0.8912509f;
    gain = (int32_t)(g + 0.5f);
}

static void __not_in_flash_func(sound)(int i)
{
    uint32_t *d = b->snd[i];
    uint32_t n = cfg.sound(d, SAMPLES);
    const int32_t g = gain;
    if (g != 4096)
        for (uint32_t k = 0; k < n; k++)
        {
            int32_t l = (int16_t)(d[k] >> 16) * g >> 12, r = (int16_t)d[k] * g >> 12;
            l = l > 32767 ? 32767 : l < -32768 ? -32768 : l;
            r = r > 32767 ? 32767 : r < -32768 ? -32768 : r;
            d[k] = (uint32_t)l << 16 | (uint16_t)r;
        }
    while (n < SAMPLES)
        ((volatile uint32_t *)d)[n++] = 0;
}

static void __not_in_flash_func(dma_irq)(void)
{
    const uint32_t s = dma_hw->ints0;
    for (int i = 0; i < 2; i++)
        if (s & 1u << ch_snd[i])
        {
            dma_hw->ints0 = 1u << ch_snd[i];
            dma_hw->ch[ch_snd[i]].read_addr = (uint32_t)b->snd[i];
            sound(i);
        }
    if (!(s & 1u << ch_px))
        return;
    dma_hw->ints0 = 1u << ch_px;
    playing ^= 1;
    if (count[playing])
    {
        send(playing);
        fill(playing ^ 1);
        return;
    }
    ili9341_end_window();
    frames++;
    if (wipe)
    {
        wipe = false;
        last_box = (box_t){0, 0, 0, 0};
        last_box.p0 = pages;
        last_box.r0 = height;
    }
    wait_from = timer1_hw->timerawl;
    try_start();
}

static void __not_in_flash_func(alarm_irq)(void)
{
    timer1_hw->armed = 1u << ALARM;
    hw_clear_bits(&timer1_hw->intf, 1u << ALARM);
    timer1_hw->intr = 1u << ALARM;
    try_start();
}

void __not_in_flash_func(lcd_auto_view)(uint32_t size, int format, bool wide87)
{
    want_size = size;
    want_mode = (uint8_t)(format | wide87 << 2);
}

bool lcd_auto_touch_raw(int *u, int *v)
{
    const uint32_t t = touch_now;
    *u = t >> 12 & 0xFFF;
    *v = t & 0xFFF;
    return t >> 31;
}

void lcd_auto_touch_calibrate(const int32_t c[6])
{
    touch_ok = c != NULL;
    if (c)
        memcpy(touch_cal, c, sizeof touch_cal);
}

bool lcd_auto_touch_calibrated(void) { return touch_ok; }

bool lcd_auto_touch(int *x, int *y)
{
    int u, v;
    if (!touch_ok || !lcd_auto_touch_raw(&u, &v))
        return false;
    const int32_t *c = touch_cal;
    int a = (int)(((int64_t)c[0] * u + (int64_t)c[1] * v + c[2]) >> 16);
    int b = (int)(((int64_t)c[3] * u + (int64_t)c[4] * v + c[5]) >> 16);
    if (want_turned)
        a = 319 - a, b = 239 - b;
    *x = a < 0 ? 0 : a > 319 ? 319 : a;
    *y = b < 0 ? 0 : b > 239 ? 239 : b;
    return true;
}

void lcd_auto_rotate(bool on) { want_turned = on; }
bool lcd_auto_touch_fb(int *x, int *y)
{
    if (!lcd_auto_touch(x, y) || !pages || !height)
        return false;
    const int w = now_size & 0xFFFF, h = now_size >> 16;
    const bool wide = (now_mode & 4) && w == 320 && h == 240;
    const int a = *x - page0, b0 = *y - top;
    if (a < 0 || a >= pages || b0 < 0 || b0 >= height)
        return false;
    *x = wide ? 34 + a * 252 / 288 : a * w / pages;
    *y = b0 * h / height;
    return true;
}

bool lcd_auto_turned(void) { return want_turned; }
uint32_t lcd_auto_frames(void) { return frames; }

// ---- set-up ----
bool lcd_auto_start(const lcd_auto_config_t *c)
{
    cfg = *c;
    want_turned = c->rotate;
    b = (buffers_t *)calloc(1, sizeof *b);
    lcd_auto_band_buffer = (uint16_t *)calloc(384 * 16, 2);
    if (!b || !lcd_auto_band_buffer)
        return false;
    gpio_init(LCD_AUTO_T_CS);
    gpio_put(LCD_AUTO_T_CS, 1);
    gpio_set_dir(LCD_AUTO_T_CS, GPIO_OUT);
    gpio_init(LCD_AUTO_T_IRQ);
    gpio_pull_up(LCD_AUTO_T_IRQ);
    touch_div = (uint16_t)(clock_get_hz(clk_peri) / 2000000);
    if (touch_div > 252)
        touch_div = 252;
    const ili9341_config_t p = {
        .spi = LCD_AUTO_SPI, .pin_sck = LCD_AUTO_SCK, .pin_mosi = LCD_AUTO_MOSI, .pin_miso = LCD_AUTO_MISO,
        .pin_cs = LCD_AUTO_CS, .pin_dc = LCD_AUTO_DC, .pin_rst = -1, .pin_bl = LCD_AUTO_BL, .pin_hold_high = -1,
        .write_hz = c->hz, .read_hz = 6000000, .spi_mode = 3};
    ili9341_init(&p, 60000);
    in = ili9341_get_info();
    page_ns = (uint32_t)(240ull * 16 * 1000000000 / in->write_hz);
    gap_us = in->lines ? in->lines * in->line_ns / 1000 - 300 : 16000;
    printf("LCD: SPI at %lu kHz, %u lines of %lu ns\n", (unsigned long)(in->write_hz / 1000), in->lines,
           (unsigned long)in->line_ns);

    ch_px = dma_claim_unused_channel(true);
    dma_channel_config d = dma_channel_get_default_config(ch_px);
    channel_config_set_transfer_data_size(&d, DMA_SIZE_16);
    channel_config_set_dreq(&d, ili9341_tx_dreq());
    dma_channel_configure(ch_px, &d, ili9341_tx_fifo(), b->px[0], 1, false);
    ctrl_px = channel_config_get_ctrl_value(&d);

    PIO pio = LCD_AUTO_I2S_PIO;
    const uint off = pio_add_program(pio, &lcd_auto_i2s_program);
    const uint sm = pio_claim_unused_sm(pio, true);
    pio_sm_config s = lcd_auto_i2s_program_get_default_config(off);
    sm_config_set_out_pins(&s, LCD_AUTO_I2S_DIN, 1);
    sm_config_set_sideset_pins(&s, LCD_AUTO_I2S_BCLK);
    sm_config_set_out_shift(&s, false, true, 32);
    sm_config_set_fifo_join(&s, PIO_FIFO_JOIN_TX);
    // in 1/256, rounded: 48 kHz is exact at 252 and 504 MHz
    const uint32_t div = (uint32_t)((clock_get_hz(clk_sys) * 4ull + c->rate / 2) / c->rate);
    sm_config_set_clkdiv_int_frac8(&s, div >> 8, div & 255);
    const uint pin[3] = {LCD_AUTO_I2S_DIN, LCD_AUTO_I2S_BCLK, LCD_AUTO_I2S_BCLK + 1};
    for (int i = 0; i < 3; i++)
        pio_gpio_init(pio, pin[i]);
    pio_sm_init(pio, sm, off + lcd_auto_i2s_offset_start, &s);
    pio_sm_set_consecutive_pindirs(pio, sm, LCD_AUTO_I2S_DIN, 1, true);
    pio_sm_set_consecutive_pindirs(pio, sm, LCD_AUTO_I2S_BCLK, 2, true);
    ch_snd[0] = dma_claim_unused_channel(true);
    ch_snd[1] = dma_claim_unused_channel(true);
    for (int i = 0; i < 2; i++)
    {
        d = dma_channel_get_default_config(ch_snd[i]);
        channel_config_set_dreq(&d, pio_get_dreq(pio, sm, true));
        channel_config_set_chain_to(&d, ch_snd[i ^ 1]);
        channel_config_set_high_priority(&d, true);
        dma_channel_configure(ch_snd[i], &d, &pio->txf[sm], b->snd[i], SAMPLES, false);
    }
    pio_sm_set_enabled(pio, sm, true);
    return true;
}

void lcd_auto_run(void)
{
    now_size = 0;
    irq_set_exclusive_handler(DMA_IRQ_0, dma_irq);
    dma_hw->ints0 = 1u << ch_px | 1u << ch_snd[0] | 1u << ch_snd[1];
    dma_hw->inte0 |= 1u << ch_px | 1u << ch_snd[0] | 1u << ch_snd[1];
    irq_set_enabled(DMA_IRQ_0, true);
    irq_set_exclusive_handler(TIMER1_IRQ_1, alarm_irq);
    hw_set_bits(&timer1_hw->inte, 1u << ALARM);
    irq_set_enabled(TIMER1_IRQ_1, true);
    lcd_tick_start(cfg.vblank, VBLANK_US);
    dma_channel_start(ch_snd[0]);
    alarm_in(3000); // after the first tick has given the view
}
#endif

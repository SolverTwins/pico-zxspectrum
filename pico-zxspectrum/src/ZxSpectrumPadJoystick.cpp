// SPDX-License-Identifier: MIT
#include "ZxSpectrumPadJoystick.h"
#include "pico/stdlib.h"
#include "tusb.h"
#include "hid_host_joy.h"
#ifdef ZX_PANEL
#include "ZxPanelRenderLoop.h"
#endif

// NES or SNES pads wired to GPIO, on the pins of pico_shared's HW_CONFIG 7
#ifdef PAD_WIRED_CLK
static const uint8_t CLK[2] = { PAD_WIRED_CLK, PAD_WIRED_CLK_1 };
static const uint8_t DAT[2] = { PAD_WIRED_DATA, PAD_WIRED_DATA_1 };
static const uint8_t LAT[2] = { PAD_WIRED_LAT, PAD_WIRED_LAT_1 };
#endif

#define P(B) (1u << ZxPad##B)
#define NES    0x100
#define MANTA  0x200
#define MANTA2 0x400

// 16 bits out of the pad's shift register, 1 = pressed. After the 8 buttons of a
// NES pad come 8 zeros on the wire; a SNES pad ends in four bits that are high,
// and so does the pull-up when nothing is connected.
uint32_t zxWiredPad(uint32_t raw) {
  uint32_t r = 0;
  const bool snes = !(raw & 0xf000);
  if (raw & 0x0001) r |= snes ? P(B) : P(A);
  if (raw & 0x0002) r |= snes ? P(Y) : P(B);
  if (raw & 0x0004) r |= P(Select);
  if (raw & 0x0008) r |= P(Start);
  if (raw & 0x0010) r |= P(Up);
  if (raw & 0x0020) r |= P(Down);
  if (raw & 0x0040) r |= P(Left);
  if (raw & 0x0080) r |= P(Right);
  if (snes) {
    if (raw & 0x0100) r |= P(A);
    if (raw & 0x0200) r |= P(X);
    if (raw & 0x0400) r |= P(L);
    if (raw & 0x0800) r |= P(R);
  }
  return r;
}

ZxSpectrumPadJoystick::ZxSpectrumPadJoystick(ZxPadMap *map) :
  _map(map), _pads{0, 0}, _wired{0, 0}, _nes{0, 0}, _wBit(0), _wRaw{0, 0}
{
}

void zxPadBase(ZxPadMap *map, ZxSpectrumJoystickMode mode) {
  switch (mode) {
    case ZxSpectrumJoystickModeSinclairLR: map->base(ZxPadBaseSinclair2, ZxPadBaseSinclair1); break;
    case ZxSpectrumJoystickModeSinclairRL: map->base(ZxPadBaseSinclair1, ZxPadBaseSinclair2); break;
    case ZxSpectrumJoystickModeCursor:     map->base(ZxPadBaseCursor, ZxPadBaseSinclair1); break;
    case ZxSpectrumJoystickModeQaop:       map->base(ZxPadBaseQaop, ZxPadBaseSinclair1); break;
    default:                               map->base(ZxPadBaseKempston, ZxPadBaseSinclair1); break;
  }
}

void ZxSpectrumPadJoystick::mode(ZxSpectrumJoystickMode mode) {
  ZxSpectrumJoystick::mode(mode);
  zxPadBase(_map, mode);
}

void ZxSpectrumPadJoystick::init() {
#ifdef PAD_WIRED_CLK
  for (uint32_t i = 0; i < 2; ++i) {
    gpio_init(CLK[i]); gpio_set_dir(CLK[i], GPIO_OUT); gpio_put(CLK[i], 1);
    gpio_init(LAT[i]); gpio_set_dir(LAT[i], GPIO_OUT); gpio_put(LAT[i], 0);
    gpio_init(DAT[i]); gpio_set_dir(DAT[i], GPIO_IN);  gpio_pull_up(DAT[i]);
  }
#endif
}

bool ZxSpectrumPadJoystick::isConnectedL() {
  tusb_hid_simple_joystick_t* j[2];
  return tuh_hid_get_simple_joysticks(j, 2) > 0;
}

bool ZxSpectrumPadJoystick::isConnectedR() {
  tusb_hid_simple_joystick_t* j[2];
  return tuh_hid_get_simple_joysticks(j, 2) > 1;
}

uint32_t ZxSpectrumPadJoystick::usbPad(uint32_t i, void *ptr) {
  tusb_hid_simple_joystick_t *j = (tusb_hid_simple_joystick_t *)ptr;
  if (!j->has_values) return 0;
  const tusb_hid_simple_joystick_values_t *v = &j->values;
  uint32_t r = 0;

  const uint32_t dev = j->key.elements.dev_addr;
  if ((_nes[i] & 0xff) != dev) {
    uint16_t vid = 0, pid = 0;
    tuh_vid_pid_get(dev, &vid, &pid);
    _nes[i] = dev | (vid == 0x081f && pid == 0xe401 ? MANTA | NES : 0) |
                    (vid == 0x0810 && pid == 0xe501 ? MANTA2 : 0);
  }
  // The cheap NES and SNES shaped pads, read the way pico_shared does
  if ((_nes[i] & (MANTA | MANTA2)) && j->raw_length == 8) {
    const uint32_t x = j->raw[_nes[i] & MANTA ? 0 : 3];
    const uint32_t y = j->raw[_nes[i] & MANTA ? 1 : 4];
    const uint32_t b = j->raw[5] >> 4 | j->raw[6] << 4;
    if (x < 0x40) r |= P(Left); else if (x >= 0xc0) r |= P(Right);
    if (y < 0x40) r |= P(Up); else if (y >= 0xc0) r |= P(Down);
    return r | buttons(i, b);
  }

  // XInput pads (Xbox): hid_host leaves their sticks without a dead zone
  const bool xinput = j->hat.length > 0 && j->axis_x1.logical_min == -16384;
  const int32_t xl = xinput ? -12000 : j->axis_x1.threshold_min;
  const int32_t xh = xinput ?  12000 : j->axis_x1.threshold_max;
  const int32_t yl = xinput ? -12000 : j->axis_y1.threshold_min;
  const int32_t yh = xinput ?  12000 : j->axis_y1.threshold_max;
  if (v->y1 <= yl) r |= P(Up); else if (v->y1 >= yh) r |= P(Down);
  if (v->x1 <= xl) r |= P(Left); else if (v->x1 >= xh) r |= P(Right);
  if (j->hat.length > 0) {
    // 0 up, then clockwise, 8 or more centred
    static const uint8_t HAT[8] = { P(Up), P(Up) | P(Right), P(Right), P(Down) | P(Right),
                                    P(Down), P(Down) | P(Left), P(Left), P(Up) | P(Left) };
    int32_t h = v->hat;
    if (j->hat.logical_min == 1) h -= 1;
    if (h >= 0 && h < 8) r |= HAT[h];
  }

  const uint32_t b = v->buttons;
  if (xinput) {
    r |= (b & 0x001 ? P(A) : 0) | (b & 0x002 ? P(B) : 0) | (b & 0x004 ? P(X) : 0) | (b & 0x008 ? P(Y) : 0);
    return r | (buttons(i, b & ~0x00fu));
  }
  return r | buttons(i, b);
}

// The usual order of cheap pads and of PlayStation ones, which starts with the
// upper or left button. A NES pad has only the first two: they are its B and A.
// The first press of the third or fourth tells a SNES pad.
uint32_t ZxSpectrumPadJoystick::buttons(uint32_t i, uint32_t b) {
  uint32_t r = 0;
  if (b & 0x00c) _nes[i] &= ~NES;
  if (_nes[i] & NES) r |= (b & 0x001 ? P(B) : 0) | (b & 0x002 ? P(A) : 0);
  else r |= (b & 0x001 ? P(X) : 0) | (b & 0x002 ? P(A) : 0) | (b & 0x004 ? P(B) : 0) | (b & 0x008 ? P(Y) : 0);
  if (b & 0x010) r |= P(L);
  if (b & 0x020) r |= P(R);
  if (b & 0x100) r |= P(Select);
  if (b & 0x200) r |= P(Start);
  return r;
}

// One latch and 16 clocks, two of them at a time: the main loop comes by about
// once a millisecond and is not held up for more than a few microseconds.
void ZxSpectrumPadJoystick::pollWired() {
#ifdef PAD_WIRED_CLK
  if (_wBit == 0) {
    gpio_put(LAT[0], 1); gpio_put(LAT[1], 1);
    busy_wait_us_32(6);
    gpio_put(LAT[0], 0); gpio_put(LAT[1], 0);
    busy_wait_us_32(3);
    _wRaw[0] = _wRaw[1] = 0;
  }
  for (uint32_t n = 0; n < 2; ++n) {
    for (uint32_t i = 0; i < 2; ++i) if (!gpio_get(DAT[i])) _wRaw[i] |= 1u << _wBit;
    gpio_put(CLK[0], 0); gpio_put(CLK[1], 0);
    busy_wait_us_32(3);
    gpio_put(CLK[0], 1); gpio_put(CLK[1], 1);
    busy_wait_us_32(3);
    ++_wBit;
  }
  if (_wBit < 16) return;
  _wBit = 0;
  for (uint32_t i = 0; i < 2; ++i) _wired[i] = zxWiredPad(_wRaw[i]);
#endif
}

void ZxSpectrumPadJoystick::poll() {
  tusb_hid_simple_joystick_t *j[2];
  const uint32_t n = tuh_hid_get_simple_joysticks(j, 2);
  for (uint32_t i = 0; i < 2; ++i) _pads[i] = i < n ? usbPad(i, j[i]) : 0;
  pollWired();
#ifdef ZX_PANEL
  _pads[0] |= ZxPanelPad();
#endif
  _map->pads(_pads[0] | _wired[0], _pads[1] | _wired[1]);
}

// SPDX-License-Identifier: MIT
// Game pads with all their buttons (USB, and NES/SNES pads on GPIO), going
// through a ZxPadMap instead of a fixed joystick interface.
#pragma once
#include "ZxSpectrumJoystick.h"
#include "ZxPadMap.h"

class ZxSpectrumPadJoystick : public ZxSpectrumJoystick {
private:
  ZxPadMap *_map;
  uint32_t _pads[2];    // what the USB pads hold down
  uint32_t _wired[2];   // and the pads on GPIO
  uint32_t _nes[2];     // what the USB pad is, with its device address
  uint32_t _wBit;
  uint32_t _wRaw[2];

  uint32_t __not_in_flash_func(usbPad)(uint32_t i, void *joystick);
  uint32_t __not_in_flash_func(buttons)(uint32_t i, uint32_t b);
  void __not_in_flash_func(pollWired)();
public:
  ZxSpectrumPadJoystick(ZxPadMap *map);
  void init();
  // Read the pads. Call once every trip round the main loop.
  void __not_in_flash_func(poll)();
  uint32_t pads() const { return _pads[0] | _wired[0] | _pads[1] | _wired[1]; }

  // Choose one of the built-in mappings
  virtual void mode(ZxSpectrumJoystickMode mode);
  using ZxSpectrumJoystick::mode;

  virtual uint8_t __not_in_flash_func(kempston)() { return _map->kempston(); }
  virtual uint8_t __not_in_flash_func(getKempston)() { return _map->kempston(); }
  // The Sinclair interfaces are keys, see ZxSpectrumKeyboard::read
  virtual uint8_t __not_in_flash_func(sinclairL)() { return 0xff; }
  virtual uint8_t __not_in_flash_func(sinclairR)() { return 0xff; }
  virtual uint8_t joy1() { return 0; }
  virtual bool isConnectedL();
  virtual bool isConnectedR();
};

uint32_t zxWiredPad(uint32_t raw);
void zxPadBase(ZxPadMap *map, ZxSpectrumJoystickMode mode);

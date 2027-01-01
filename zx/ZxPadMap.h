// SPDX-License-Identifier: MIT
// What the buttons of a game pad do on the Spectrum: Kempston bits and/or keys
// of the 8 x 5 keyboard matrix, for two pads. A mapping is one of the built-in
// ones (Kempston, Sinclair, Cursor, QAOP) and can be changed button by button
// from a text file next to the game (docs/JoystickCfg.md).
//
// Portable: no Pico headers in here, so test/host can build it.
#pragma once
#include <stdint.h>
#include <string>

enum ZxPadButton {
  ZxPadUp, ZxPadDown, ZxPadLeft, ZxPadRight,
  ZxPadA, ZxPadB, ZxPadX, ZxPadY, ZxPadL, ZxPadR, ZxPadSelect, ZxPadStart,
  ZxPadButtons
};

enum ZxPadBase {
  ZxPadBaseKempston,
  ZxPadBaseSinclair1, // 6 left, 7 right, 8 down, 9 up, 0 fire
  ZxPadBaseSinclair2, // 1 left, 2 right, 3 down, 4 up, 5 fire
  ZxPadBaseCursor,    // 5 left, 6 down, 7 up, 8 right, 0 fire
  ZxPadBaseQaop,      // Q up, A down, O left, P right, space fire
  ZxPadBaseNone
};

// Kempston port 31
#define ZX_KEMPSTON_RIGHT 0x01
#define ZX_KEMPSTON_LEFT  0x02
#define ZX_KEMPSTON_DOWN  0x04
#define ZX_KEMPSTON_UP    0x08
#define ZX_KEMPSTON_FIRE  0x10
#define ZX_KEMPSTON_FIRE2 0x20

// Up to two keys and Kempston bits, pressed together. key: 0 none, else
// 1 + row * 5 + bit, with the rows numbered as in ZxSpectrumKeyboard.
struct ZxPadStep {
  uint8_t kempston;
  uint8_t key[2];
  bool empty() const { return !kempston && !key[0] && !key[1]; }
};

#define ZX_PAD_STEPS 6
#define ZX_PAD_KEYBOARD 0xff

// One step: held for as long as the button is. More: typed one after another.
struct ZxPadBinding {
  uint8_t count;   // 0: nothing, 0xff: opens the on-screen keyboard
  ZxPadStep step[ZX_PAD_STEPS];
};

class ZxPadMap {
public:
  ZxPadMap();

  // Set both pads to a built-in mapping
  void base(ZxPadBase pad1, ZxPadBase pad2);
  void base(uint32_t pad, ZxPadBase base);

  // Apply the lines of a .cfg file to the present mapping. Returns the number
  // of lines understood; the first line that was not goes to *badLine (0: none).
  uint32_t parse(const char *text, uint32_t *badLine = 0);

  // The mapping as the text of a .cfg file
  std::string text() const;

  // Bind a button to one key of the matrix
  void bindKey(uint32_t pad, ZxPadButton button, uint8_t row, uint8_t mask);

  // A name for the mapping of pad 1: "Kempston", "Q A O P Space"...
  std::string describe() const;

  // Pressed buttons, 1 << ZxPadButton
  void pads(uint32_t pad1, uint32_t pad2);

  // Once a frame: steps the keys being typed
  void frame();

  // Type keys. The queue is emptied by clear().
  void type(const ZxPadBinding &b);
  void typeKey(uint8_t row, uint8_t mask, bool caps = false, bool sym = false);
  bool typeText(const char *value); // the syntax of a .cfg value: "j,sym+p,sym+p,enter"
  void wait(uint32_t frames);       // before the next key typed
  bool typing() const { return _qCount || _phase; }
  void clear();

  // A button bound to the on-screen keyboard was pressed and let go, on its own
  bool takeKeyboard() { const bool r = _askKeyboard; _askKeyboard = false; return r; }

  // machine= (fuse_machine of RetroArch): 48, 128, or 0 when it is not given
  uint32_t machine() const { return _machine; }

  // The keys of auto= in the .cfg file, typed after the game is loaded
  void typeAuto();

  inline uint8_t kempston() const { return _kempston; }
  // A row of the keyboard matrix, 0 = pressed
  inline uint8_t row(uint32_t i) const { return _row[i]; }

private:
  ZxPadBase _base[2];
  ZxPadBinding _map[2][ZxPadButtons];
  ZxPadBinding _auto;
  uint32_t _autoWait;
  uint32_t _machine;
  bool _askKeyboard;
  bool _alone;    // no other button since the present one went down
  uint32_t _pads[2];
  uint8_t _kempston;
  uint8_t _row[8];

  ZxPadStep _queue[16];
  uint8_t _qHead;
  uint8_t _qCount;
  uint8_t _phase; // frames left of the present key, its pause included
  uint32_t _wait;

  static ZxPadBinding baseBinding(ZxPadBase base, uint32_t button);
  static bool parseValue(const char *v, uint32_t n, ZxPadBinding *b);
  static std::string valueText(const ZxPadBinding &b);
  void push(const ZxPadStep &s);
  void press(const ZxPadStep &s);
  void update();
};

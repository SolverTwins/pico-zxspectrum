// SPDX-License-Identifier: MIT
#include "ZxPadMap.h"
#include <string.h>
#include <stdlib.h>
#include <stdio.h>

// The matrix, rows as in ZxSpectrumKeyboard, bit 0 first
static const char KEYS[] =
  "\1zxcv" "asdfg" "qwert" "12345" "09876" "poiuy" "\2lkjh" " \3mnb";

static const uint8_t KEY_CAPS = 1, KEY_ENTER = 31, KEY_SPACE = 36, KEY_SYM = 37;

static const char * const BUTTONS[ZxPadButtons] = {
  "up", "down", "left", "right", "a", "b", "x", "y", "l", "r", "select", "start"
};

static const char * const BASES[] = {
  "kempston", "sinclair1", "sinclair2", "cursor", "qaop", "none"
};

#define KEY_FRAMES 5   // a typed key is held for so many frames
#define GAP_FRAMES 8   // and released for so many before the next one: the ROM needs 5
                       // interrupts to take the same key twice, and a frame may be 1/60 s
#define AUTO_WAIT 50   // frames from the loading of a game to the keys of auto=

static uint8_t keyOf(char c) {
  if (c >= 'A' && c <= 'Z') c += 32;
  if (c <= 3) return 0;
  const char *p = strchr(KEYS, c);
  return p ? (uint8_t)(p - KEYS + 1) : 0;
}

static bool same(const char *a, uint32_t n, const char *b) {
  for (uint32_t i = 0; i < n; ++i) {
    char c = a[i];
    if (c >= 'A' && c <= 'Z') c += 32;
    if (!b[i] || c != b[i]) return false;
  }
  return !b[n];
}

ZxPadMap::ZxPadMap() {
  memset(_row, 0xff, sizeof(_row));
  _kempston = 0;
  _pads[0] = _pads[1] = 0;
  _qHead = _qCount = _phase = 0;
  _wait = 0;
  _askKeyboard = _alone = false;
  base(ZxPadBaseKempston, ZxPadBaseSinclair1);
}

ZxPadBinding ZxPadMap::baseBinding(ZxPadBase base, uint32_t button) {
  //                               up   down left right fire
  static const char KEYMAP[][6] = { "",
                                   "98670", "43125", "76580", "qaop " };
  ZxPadBinding b;
  memset(&b, 0, sizeof(b));
  if (base == ZxPadBaseNone) return b;
  // The same everywhere: Start is Enter, and Select, L and R are what the Fuse
  // core of RetroArch makes of them
  if (button == ZxPadStart) { b.count = 1; b.step[0].key[0] = KEY_ENTER; return b; }
  if (button == ZxPadSelect) { b.count = ZX_PAD_KEYBOARD; return b; }
  if (button == ZxPadL) { b.count = 1; b.step[0].key[0] = KEY_ENTER; return b; }
  if (button == ZxPadR) { b.count = 1; b.step[0].key[0] = KEY_SPACE; return b; }
  const uint32_t i = button > ZxPadA ? (uint32_t)ZxPadA : button; // A, B, X and Y: fire
  b.count = 1;
  if (base == ZxPadBaseKempston) {
    static const uint8_t K[] = {
      ZX_KEMPSTON_UP, ZX_KEMPSTON_DOWN, ZX_KEMPSTON_LEFT, ZX_KEMPSTON_RIGHT, ZX_KEMPSTON_FIRE };
    b.step[0].kempston = K[i];
  }
  else {
    b.step[0].key[0] = keyOf(KEYMAP[base][i]);
  }
  return b;
}

void ZxPadMap::base(uint32_t pad, ZxPadBase base) {
  _base[pad] = base;
  for (uint32_t i = 0; i < ZxPadButtons; ++i) _map[pad][i] = baseBinding(base, i);
}

void ZxPadMap::base(ZxPadBase pad1, ZxPadBase pad2) {
  base(0, pad1);
  base(1, pad2);
  memset(&_auto, 0, sizeof(_auto));
  _autoWait = AUTO_WAIT;
  _machine = 0;
  update();
}

void ZxPadMap::bindKey(uint32_t pad, ZxPadButton button, uint8_t row, uint8_t mask) {
  uint32_t bit = 0;
  while (bit < 4 && !(mask & (1 << bit))) ++bit;
  ZxPadBinding b;
  memset(&b, 0, sizeof(b));
  b.count = 1;
  b.step[0].key[0] = 1 + row * 5 + bit;
  _map[pad][button] = b;
  update();
}

static bool isSpace(char c) { return c == ' ' || c == '\t' || c == '\r'; }

// One name: a key, or something of the Kempston joystick
static bool parseName(const char *v, uint32_t n, ZxPadStep *s) {
  static const struct { const char *name; uint8_t key; uint8_t kempston; } NAMES[] = {
    { "enter", KEY_ENTER, 0 }, { "ent", KEY_ENTER, 0 }, { "return", KEY_ENTER, 0 },
    { "space", KEY_SPACE, 0 }, { "spc", KEY_SPACE, 0 },
    { "caps", KEY_CAPS, 0 }, { "shift", KEY_CAPS, 0 }, { "cs", KEY_CAPS, 0 },
    { "sym", KEY_SYM, 0 }, { "symbol", KEY_SYM, 0 }, { "ss", KEY_SYM, 0 },
    { "kup", 0, ZX_KEMPSTON_UP }, { "kdown", 0, ZX_KEMPSTON_DOWN },
    { "kleft", 0, ZX_KEMPSTON_LEFT }, { "kright", 0, ZX_KEMPSTON_RIGHT },
    { "kfire", 0, ZX_KEMPSTON_FIRE }, { "kfire2", 0, ZX_KEMPSTON_FIRE2 },
  };
  uint8_t key = 0;
  if (n == 1) key = keyOf(v[0]);
  for (uint32_t i = 0; !key && i < sizeof(NAMES) / sizeof(NAMES[0]); ++i) {
    if (same(v, n, NAMES[i].name)) {
      if (NAMES[i].kempston) { s->kempston |= NAMES[i].kempston; return true; }
      key = NAMES[i].key;
    }
  }
  if (!key) return false;
  if (!s->key[0]) s->key[0] = key;
  else if (!s->key[1]) s->key[1] = key;
  else return false;
  return true;
}

// "q", "caps+5", "kfire+m", "2,0" (typed one after the other), "none"
bool ZxPadMap::parseValue(const char *v, uint32_t n, ZxPadBinding *out) {
  ZxPadBinding b;
  memset(&b, 0, sizeof(b));
  if (n == 0 || same(v, n, "none")) { *out = b; return true; }
  if (same(v, n, "keyboard") || same(v, n, "osk")) { b.count = ZX_PAD_KEYBOARD; *out = b; return true; }
  uint32_t i = 0;
  while (i <= n) {
    if (b.count == ZX_PAD_STEPS) return false;
    ZxPadStep *s = &b.step[b.count++];
    while (true) {
      while (i < n && isSpace(v[i])) ++i;
      uint32_t e = i;
      while (e < n && v[e] != ',' && v[e] != '+') ++e;
      uint32_t l = e;
      while (l > i && isSpace(v[l - 1])) --l;
      if (!parseName(v + i, l - i, s)) return false;
      i = e + 1;
      if (e >= n || v[e] == ',') break;
    }
  }
  *out = b;
  return true;
}

uint32_t ZxPadMap::parse(const char *text, uint32_t *badLine) {
  uint32_t good = 0, line = 0, bad = 0;
  bool fuse = false;
  if (!strncmp(text, "\xef\xbb\xbf", 3)) text += 3;
  while (*text) {
    const char *e = text;
    while (*e && *e != '\n') ++e;
    ++line;
    const char *p = text;
    const char *q = e;
    text = *e ? e + 1 : e;
    while (p < q && isSpace(*p)) ++p;
    // Comments: a whole line, or after a value and a blank
    for (const char *c = p; c < q; ++c) {
      if ((*c == '#' || *c == ';') && (c == p || isSpace(c[-1]))) { q = c; break; }
    }
    while (q > p && isSpace(q[-1])) --q;
    if (p == q || *p == '[') continue;

    const char *n = p; // name
    while (n < q && *n != '=' && *n != ':' && !isSpace(*n)) ++n;
    const char *v = n; // value
    while (v < q && (isSpace(*v) || *v == '=' || *v == ':')) ++v;
    uint32_t nl = n - p;
    const uint32_t vl = q - v;

    bool ok = false;
    int32_t pad = 0;
    bool prefixed = false;
    if (nl > 3 && (p[0] == 'p' || p[0] == 'P') && (p[1] == '1' || p[1] == '2') && p[2] == '.') {
      pad = p[1] - '1';
      p += 3;
      nl -= 3;
      prefixed = true;
    }
    // An .opt file of RetroArch's Fuse core: fuse_joypad_up = "q". "<none>" leaves
    // the button to the joystick, which RetroBat sets to Sinclair 1, B as Up.
    if (nl > 5 && same(p, 5, "fuse_")) {
      if (!fuse) {
        fuse = true;
        this->base(0, ZxPadBaseSinclair1);
        this->base(1, ZxPadBaseKempston);
        for (uint32_t i = 0; i < 2; ++i) _map[i][ZxPadB] = _map[i][ZxPadUp];
      }
      const char *w = v;
      uint32_t wl = vl;
      if (wl > 1 && *w == '"' && w[wl - 1] == '"') { ++w; wl -= 2; }
      ok = true;
      if (nl > 12 && same(p, 12, "fuse_joypad_") && !same(w, wl, "<none>")) {
        for (uint32_t i = 0; i < ZxPadButtons; ++i)
          if (same(p + 12, nl - 12, BUTTONS[i])) ok = parseValue(w, wl, &_map[0][i]);
      }
      else if (same(p, nl, "fuse_machine")) {
        _machine = same(w, wl, "spectrum 48k") || same(w, wl, "spectrum 16k") ? 48 : 128;
      }
    }
    else if (same(p, nl, "machine")) {
      ok = same(v, vl, "48") || same(v, vl, "128") || same(v, vl, "48k") || same(v, vl, "128k");
      if (ok) _machine = *v == '4' ? 48 : 128;
    }
    else if (same(p, nl, "joy") || same(p, nl, "joystick")) {
      static const struct { const char *name; ZxPadBase base; } ALIAS[] = {
        { "sinclair", ZxPadBaseSinclair1 }, { "interface2", ZxPadBaseSinclair1 },
        { "protek", ZxPadBaseCursor }, { "agf", ZxPadBaseCursor },
        { "keys", ZxPadBaseQaop }, { "keyboard", ZxPadBaseQaop },
      };
      int32_t base = -1;
      for (uint32_t i = 0; i < sizeof(BASES) / sizeof(BASES[0]); ++i)
        if (same(v, vl, BASES[i])) base = i;
      for (uint32_t i = 0; i < sizeof(ALIAS) / sizeof(ALIAS[0]); ++i)
        if (same(v, vl, ALIAS[i].name)) base = ALIAS[i].base;
      if (base >= 0) {
        this->base(pad, (ZxPadBase)base);
        // Two pads on one joystick make no sense: the second gets the other one
        if (!prefixed && base != ZxPadBaseNone)
          this->base(1, base == ZxPadBaseSinclair1 ? ZxPadBaseSinclair2 : ZxPadBaseSinclair1);
        ok = true;
      }
    }
    else if (same(p, nl, "keys")) {
      // Five keys in the order games ask for them: left right up down fire
      static const uint8_t ORDER[] = { ZxPadLeft, ZxPadRight, ZxPadUp, ZxPadDown, ZxPadA };
      ZxPadBinding b[5];
      uint32_t k = 0;
      const char *c = v;
      ok = true;
      const bool list = memchr(v, ',', vl) != 0;
      while (c < q && ok) {
        const char *s = c;
        if (list) while (c < q && *c != ',') ++c; else ++c;
        const char *t = c;
        while (s < t && isSpace(*s)) ++s;
        while (t > s && isSpace(t[-1])) --t;
        if (list && c < q) ++c;
        if (s == t) { if (list) ok = false; continue; }
        ok = k < 5 && parseValue(s, t - s, &b[k]) && b[k].count == 1;
        ++k;
      }
      // Without a fifth key fire is space: "OPQA"
      if (ok && k == 4) { parseValue("space", 5, &b[4]); k = 5; }
      ok = ok && k == 5;
      if (ok) {
        for (uint32_t i = 0; i < 5; ++i) _map[pad][ORDER[i]] = b[i];
        _map[pad][ZxPadB] = _map[pad][ZxPadX] = _map[pad][ZxPadY] = b[4];
      }
    }
    else if (same(p, nl, "auto")) {
      ok = parseValue(v, vl, &_auto) && _auto.count <= ZX_PAD_STEPS;
      if (!ok) _auto.count = 0;
    }
    else if (same(p, nl, "autowait")) {
      const long w = strtol(v, 0, 10);
      ok = vl && *v >= '0' && *v <= '9' && w <= 3000;
      if (ok) _autoWait = w;
    }
    else {
      ZxPadBinding b;
      if (same(p, nl, "fire")) {
        ok = parseValue(v, vl, &b);
        if (ok) _map[pad][ZxPadA] = _map[pad][ZxPadB] = _map[pad][ZxPadX] = _map[pad][ZxPadY] = b;
      }
      else for (uint32_t i = 0; i < ZxPadButtons && !ok; ++i) {
        if (same(p, nl, BUTTONS[i])) {
          ok = parseValue(v, vl, &b);
          if (ok) _map[pad][i] = b;
          break;
        }
      }
    }
    if (ok) ++good;
    else if (!bad) bad = line;
  }
  if (badLine) *badLine = bad;
  update();
  return good;
}

std::string ZxPadMap::valueText(const ZxPadBinding &b) {
  static const char * const K[] = { "kright", "kleft", "kdown", "kup", "kfire", "kfire2" };
  std::string r;
  if (b.count == ZX_PAD_KEYBOARD) return "keyboard";
  for (uint32_t i = 0; i < b.count; ++i) {
    if (i) r += ',';
    bool first = true;
    for (uint32_t k = 0; k < 6; ++k) if (b.step[i].kempston & (1 << k)) {
      if (!first) r += '+';
      r += K[k];
      first = false;
    }
    for (uint32_t k = 0; k < 2; ++k) if (b.step[i].key[k]) {
      if (!first) r += '+';
      first = false;
      const char c = KEYS[b.step[i].key[k] - 1];
      switch (c) {
        case 1: r += "caps"; break;
        case 2: r += "enter"; break;
        case 3: r += "sym"; break;
        case ' ': r += "space"; break;
        default: r += c; break;
      }
    }
  }
  return r.empty() ? "none" : r;
}

std::string ZxPadMap::text() const {
  std::string r = "# Joystick of this game, see JoystickCfg.md\n";
  // joy= sets both pads, so p2.joy= comes right after it
  r += "joy="; r += BASES[_base[0]]; r += '\n';
  r += "p2.joy="; r += BASES[_base[1]]; r += '\n';
  for (uint32_t p = 0; p < 2; ++p) {
    const char *pre = p ? "p2." : "";
    for (uint32_t i = 0; i < ZxPadButtons; ++i) {
      const std::string v = valueText(_map[p][i]);
      // Pad 1 in full, as a file to edit. Pad 2 only what differs.
      if (p && v == valueText(baseBinding(_base[p], i))) continue;
      r += pre; r += BUTTONS[i]; r += '='; r += v; r += '\n';
    }
  }
  if (_machine) r += "machine=" + std::to_string(_machine) + "\n";
  if (_auto.count) {
    r += "auto="; r += valueText(_auto); r += '\n';
    if (_autoWait != AUTO_WAIT) r += "autowait=" + std::to_string(_autoWait) + "\n";
  }
  return r;
}

std::string ZxPadMap::describe() const {
  static const char * const N[] = {
    "Kempston", "Sinclair 1", "Sinclair 2", "Cursor", "Q A O P Space" };
  static const uint8_t ORDER[] = { ZxPadUp, ZxPadDown, ZxPadLeft, ZxPadRight, ZxPadA };
  for (uint32_t b = 0; b < sizeof(N) / sizeof(N[0]); ++b) {
    bool eq = true;
    for (uint32_t i = 0; i < 5 && eq; ++i)
      eq = valueText(_map[0][ORDER[i]]) == valueText(baseBinding((ZxPadBase)b, ORDER[i]));
    if (eq) return N[b];
  }
  std::string r;
  for (uint32_t i = 0; i < 5; ++i) {
    if (i) r += ' ';
    r += valueText(_map[0][ORDER[i]]);
  }
  return r;
}

void ZxPadMap::press(const ZxPadStep &s) {
  _kempston |= s.kempston;
  for (uint32_t k = 0; k < 2; ++k) if (s.key[k]) {
    const uint32_t i = s.key[k] - 1;
    _row[i / 5] &= ~(1 << (i % 5));
  }
}

void ZxPadMap::update() {
  _kempston = 0;
  memset(_row, 0xff, sizeof(_row));
  for (uint32_t p = 0; p < 2; ++p) {
    uint32_t b = _pads[p];
    for (uint32_t i = 0; b; ++i, b >>= 1) {
      if ((b & 1) && _map[p][i].count == 1) press(_map[p][i].step[0]);
    }
  }
  if (_phase > GAP_FRAMES) press(_queue[_qHead]);
}

void ZxPadMap::pads(uint32_t pad1, uint32_t pad2) {
  const uint32_t now[2] = { pad1, pad2 };
  if (now[0] == _pads[0] && now[1] == _pads[1]) return;
  for (uint32_t p = 0; p < 2; ++p) {
    const uint32_t down = now[p] & ~_pads[p];
    const uint32_t up = _pads[p] & ~now[p];
    // On its release, as Select is also half of the way into the menu
    for (uint32_t i = 0; i < ZxPadButtons; ++i) {
      if ((up & (1 << i)) && _alone && _map[p][i].count == ZX_PAD_KEYBOARD) _askKeyboard = true;
    }
    if (down) _alone = !_pads[0] && !_pads[1] && !(down & (down - 1));
    _pads[p] = now[p];
    for (uint32_t i = 0; i < ZxPadButtons; ++i) {
      if ((down & (1 << i)) && _map[p][i].count > 1 && _map[p][i].count <= ZX_PAD_STEPS) type(_map[p][i]);
    }
  }
  update();
}

void ZxPadMap::push(const ZxPadStep &s) {
  const uint32_t n = sizeof(_queue) / sizeof(_queue[0]);
  if (_qCount < n) _queue[(_qHead + _qCount++) % n] = s;
}

void ZxPadMap::type(const ZxPadBinding &b) {
  for (uint32_t i = 0; i < b.count; ++i) push(b.step[i]);
}

void ZxPadMap::typeKey(uint8_t row, uint8_t mask, bool caps, bool sym) {
  uint32_t bit = 0;
  while (bit < 4 && !(mask & (1 << bit))) ++bit;
  ZxPadStep s = { 0, { (uint8_t)(1 + row * 5 + bit), (uint8_t)(caps ? KEY_CAPS : sym ? KEY_SYM : 0) } };
  push(s);
}

bool ZxPadMap::typeText(const char *value) {
  ZxPadBinding b;
  if (!parseValue(value, strlen(value), &b)) return false;
  type(b);
  return true;
}

void ZxPadMap::wait(uint32_t frames) { _wait = frames; }

void ZxPadMap::typeAuto() {
  clear();
  if (_auto.count) {
    wait(_autoWait);
    type(_auto);
  }
}

void ZxPadMap::clear() {
  _qHead = _qCount = _phase = 0;
  _wait = 0;
  update();
}

void ZxPadMap::frame() {
  if (_phase) {
    if (--_phase == 0) {
      _qHead = (_qHead + 1) % (sizeof(_queue) / sizeof(_queue[0]));
      --_qCount;
    }
    if (_phase == GAP_FRAMES) update();
    if (_phase) return;
  }
  if (_wait) { --_wait; return; }
  if (_qCount) {
    _phase = KEY_FRAMES + GAP_FRAMES;
    update();
  }
}

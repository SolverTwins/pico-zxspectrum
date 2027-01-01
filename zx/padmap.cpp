// SPDX-License-Identifier: MIT
#include "padmap.h"
#include "ZxPadMap.h"

static ZxPadMap &map()
{
    static ZxPadMap m;
    return m;
}

void zx_cfg_load(const char *text, int joystick)
{
    static const ZxPadBase first[] = {ZxPadBaseKempston, ZxPadBaseKempston, ZxPadBaseSinclair1, ZxPadBaseSinclair2, ZxPadBaseCursor, ZxPadBaseQaop};
    ZxPadMap &m = map();
    m.clear();
    const ZxPadBase one = first[joystick], two = one == ZxPadBaseSinclair1 ? ZxPadBaseSinclair2 : ZxPadBaseSinclair1;
    m.base(one, two);
    if (text)
    {
        m.parse(text);
        if (joystick) // chosen by hand: of the file, only the computer and the keys it types
        {
            m.base(0, one);
            m.base(1, two);
        }
    }
}
int zx_cfg_machine(void) { return map().machine(); }
void zx_cfg_auto(void) { map().typeAuto(); }
int zx_cfg_pads(uint32_t p1, uint32_t p2)
{
    ZxPadMap &m = map();
    m.pads(p1, p2);
    m.frame();
    return m.takeKeyboard();
}
uint8_t zx_cfg_keys(uint8_t rows[8])
{
    ZxPadMap &m = map();
    for (int i = 0; i < 8; i++)
        rows[i] = ~m.row(i) & 0x1f;
    return m.kempston();
}

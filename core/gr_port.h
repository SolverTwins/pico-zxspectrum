/* build glue: where the hot code and tables go */
#ifndef GR_PORT_H
#define GR_PORT_H
#if defined(PICO_ON_DEVICE) && PICO_ON_DEVICE
#include "pico.h"
#define GR_HOT(f) __not_in_flash_func(f)
#define GR_RAM_CONST __not_in_flash("hcro")
#else
#define GR_HOT(f) f
#define GR_RAM_CONST
#endif
#define GR_Z80_HOT(f) GR_HOT(f)
#define GR_RODATA GR_RAM_CONST
#endif

/* The pad of each game, from the .cfg file beside it (ZxPadMap), for the C code */
#ifndef ZX_PADMAP_H
#define ZX_PADMAP_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
/* The text of the game's file, or NULL; joystick: 0 what it says, 1 Kempston... (the setting) */
void zx_cfg_load(const char *text, int joystick);
int zx_cfg_machine(void);                  /* 48, 128, or 0 */
void zx_cfg_auto(void);                    /* the keys to type once the game is there */
/* the buttons held, 1 << ZxPadButton; 1: the keyboard on the screen is asked for */
int zx_cfg_pads(uint32_t p1, uint32_t p2);
uint8_t zx_cfg_keys(uint8_t rows[8]);      /* 1: pressed. Returns the Kempston joystick */
#ifdef __cplusplus
}
#endif
#endif

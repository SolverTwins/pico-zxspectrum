// The picture on an SPI ILI9341 and the sound on an I2S amplifier, when a panel answers at the
// start (panel/lcd_auto); otherwise the same program goes on with DVI. Built with ZX_PANEL.
#pragma once
#include "ZxSpectrum.h"
#include "ZxSpectrumMenu.h"
#include "ZxSpectrumAudioDriverEnum.h"

bool ZxPanelDetect();      // ask the panel; the first thing main() does
bool ZxPanelActive();
void ZxPanelOptions();     // read /lcd.txt, once the card is mounted
void ZxPanelRenderLoopInit();
void ZxPanelRenderLoop(
    ZxSpectrum &zxSpectrum,
    volatile uint &frames,
    bool &showMenu,
    volatile bool &toggleMenu,
    ZxSpectrumMenu& picoRootWin);
zx_spectrum_audio_driver_enum_t ZxPanelAudioDefault();
bool ZxPanelAudioReady();
// The touch screen (calibrated by the boot loader, /touch.txt) as a pad, ZxPadButton bits.
// Corners: top left Select + Start, the menu; top right Select, the keyboard; bottom right Start.
// In the menu the top left is back, and the rest a d-pad with A in the middle.
uint32_t ZxPanelPad();
// A tap on a key of the keyboard on the screen, once for each touch
bool ZxPanelKeyTap(int32_t &row, int32_t &col);
void ZxPanelAudioPut(uint32_t left, uint32_t right);

# pico-zxspectrum

[En español](README.es.md)

[fruit-bat's pico-zxspectrum](https://github.com/fruit-bat/pico-zxspectrum) (MIT licence), adapted to the Waveshare RP2350-PiZero and pico-bootLoader. The emulator and the credit for it are his. `pico-zxspectrum/` is his source with the changes in it, at commit `499a053`, without his compiled files and pictures. `patches/` has the changes to the repositories it needs, which `build.sh` fetches.

On the RP2350-PiZero the picture goes to an ILI9341 panel when one is connected, and to HDMI when not, wired like this: [wiring and touch](https://github.com/SolverTwins/pico-bootLoader-extra/blob/main/docs/SCREEN.md).

<img src="docs/zxspectrum.png" width="400">

## Hardware

A **Waveshare RP2350-PiZero** (HW_CONFIG 7) with 8 MB of PSRAM soldered on, with [pico-bootLoader](https://github.com/PicoPlus-devel/pico-bootLoader). It is the only board it has been tried on. The code also compiles for Frank's HSTX boards, where nobody has tried it yet.

The picture goes to HDMI, or to an ILI9341 panel when one is connected: [wiring and touch](https://github.com/SolverTwins/pico-bootLoader-extra/blob/main/docs/SCREEN.md).

**Overclock:** 504 MHz at 1.70 V, well above the official limits of the RP2350. Not every chip will take it. You use it at your own risk.

## Installing

1. Set up the card with [pico-bootLoader](https://github.com/PicoPlus-devel/pico-bootLoader).
2. The easy way is the complete package of [pico-bootLoader-extra](https://github.com/SolverTwins/pico-bootLoader-extra/releases): it has this program, its picture in the menu, and a script for Windows that copies your own games to their folders.
3. By hand: copy the `.uf2` to `/emu/7` on the card and add its line to `/emu/computer.txt`:

```
picoZXSpectrum;zxspectrum;ZX Spectrum (60 Hz)
picoZXSpectrum50;zxspectrum50;ZX Spectrum (50 Hz)
```

## Building

```sh
./build.sh
```

## Changes

What was changed: it is linked for the boot loader, uses USB through PIO-USB and wired NES/SNES pads, reads a key file beside each game ([JoystickCfg.md](pico-zxspectrum/docs/JoystickCfg.md)), and starts tapes by itself. Two faults of RP2350B boards were put right: the pin masks of the DVI output and of the SD card for pins 32 and up, and the reading of GPIO 29, which is D- of the USB port on this board.


## Something wrong?

[Open an issue](https://github.com/SolverTwins/pico-zxspectrum/issues/new/choose) and say which game, what happens and what START + A shows. Every program has its own list, so a fault can be followed one game at a time.

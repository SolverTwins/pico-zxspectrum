# pico-zxspectrum

[En español](README.es.md)

The ZX Spectrum 48K, 128K and +3 on an RP2350, for pico-bootLoader, with Frank Hoedemakers' graphical menu, a keyboard on the screen, tapes that load by themselves and save states.

<img src="docs/spectrum.png" width="650">

## Hardware

A **Waveshare RP2350-PiZero** (HW_CONFIG 7) with 8 MB of PSRAM soldered on, with [pico-bootLoader](https://github.com/PicoPlus-devel/pico-bootLoader). It runs at 252 MHz and the normal voltage: no overclock.

The picture goes to HDMI, or to an ILI9341 panel when one is connected: [wiring and touch](https://github.com/SolverTwins/pico-bootLoader-extra/blob/main/docs/SCREEN.md).

There are two programs. `picoSpectrum` sends 60 pictures a second, which every screen takes, and shows one of the Spectrum's twice now and then. `picoSpectrum50` sends 50, as many as the Spectrum makes, so movement is smooth; not every television takes that.

**Jose has played it on the RP2350-PiZero** (1 January 2027) and it runs very well. What is new since then, below, has only been tried on a PC and in a simulator. The earlier version, [fruit-bat's pico-zxspectrum](https://github.com/fruit-bat/pico-zxspectrum) adapted to this board, is in the branch `v0.9.6`.

## The computer alone

The list of games has the computers too. They start without a game, in their menu or in BASIC.

| Computer | ROM it needs on the card |
|---|---|
| 48K, 128K | None: they are in the program |
| +2, 48K Spanish, 128K Spanish, +2 Spanish, Inves Spectrum + | `plus2.rom`, `48es.rom`, `128es.rom`, `plus2es.rom`, `inves.rom` in `/BIOS/ZX` |
| +3 | `plus3.rom` in `/BIOS`. Not tried |

Those whose ROM is not there are not listed. **About**, in the settings, shows the machine and who made each part.

## Installing

Copy the two `.uf2` to `/emu/7` on the card of pico-bootLoader, and add to `/emu/computer.txt`:

```
picoSpectrum;zxspectrum;ZX Spectrum (60 Hz)
picoSpectrum50;zxspectrum50;ZX Spectrum (50 Hz)
```

## Files on the card

| File | Where |
|---|---|
| Games: `.z80`, `.sna`, `.tap`, `.tzx` | `/zxspectrum`, in any folders |
| Disks of the +3: `.dsk` | The same. They need `plus3.rom` (64 KB) in `/BIOS`. Not tried |
| The pad of a game: `.cfg` | Beside the game: [JoystickCfg.md](docs/JoystickCfg.md) |

## Controls

| Pad | ZX Spectrum |
|---|---|
| D-pad and buttons | What the `.cfg` of the game says; without one, a Kempston joystick |
| SELECT | Shows a keyboard on the screen: the d-pad moves, A types. Caps and Sym stay down until pressed again |
| SELECT + DOWN / UP | Save / load the state of the machine |
| SELECT + START | Settings, and leaving the game |
| START + A | Pictures per second |
| USB keyboard | Types as the Spectrum's own; F12 opens the settings |

The settings of a game choose the computer, the joystick, a key for some buttons, how tapes load, and the sound.

## State

On a PC, 532 snapshots and 147 tapes start, and a saved state goes on with the same pictures in all of them. In the simulator of the board: the menu, a game, the keyboard, the settings, a tape, and the 50 Hz program.

Not in it: the Kempston mouse, and ULAplus.

If something fails, [open an issue](https://github.com/SolverTwins/pico-zxspectrum/issues) with the name of the game. Please do not attach games.

## Building

```sh
./prepare.sh        # once: fetches pico_shared, pico_lib and tusb_xinput and applies patches/
PROJECT=picoSpectrum EXTRA_CMAKE_ARGS=-DMACHINE=zx ./bld.sh -2 -b -c 7
rm -rf build; PROJECT=picoSpectrum50 EXTRA_CMAKE_ARGS="-DMACHINE=zx -DHC_50HZ=1" ./bld.sh -2 -b -c 7
```

`PICO_SDK_PATH` and `PICO_PIO_USB_PATH` must be set. Used here: Pico SDK 2.3.1, Pico-PIO-USB `506fd82`, arm-none-eabi-gcc 13.2.1. The `.uf2` for the boot loader comes out in `releases_bl/`.

## Credits and licence

- The menu, the settings, the display, the controllers and the SD card code: **Frank Hoedemakers'** [pico_shared](https://github.com/PicoPlus-devel/pico_shared) and [pico_lib](https://github.com/PicoPlus-devel/pico_lib).
- **fruit-bat's** [pico-zxspectrum](https://github.com/fruit-bat/pico-zxspectrum) (MIT, [licence](zx/LICENSE.fruit-bat)) showed the way; the ROM images are the ones in its source.
- The Z80 is MAME's. See the files of `core/`, `cpc/` and `zx/`.
- The Spectrum ROMs are (C) Amstrad, which kindly allows them to be given with emulators and keeps the copyright.

GPL v3 ([LICENSE](LICENSE)); parts keep the licences of their authors, named in the files. Written with Anthropic Claude. No games are included.

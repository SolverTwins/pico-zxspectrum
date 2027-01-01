# pico-zxspectrum

[In English](README.md)

El ZX Spectrum 48K, 128K y +3 en un RP2350, para pico-bootLoader, con el menú gráfico de Frank Hoedemakers, teclado en pantalla, cintas que se cargan solas y partidas guardadas.

<img src="docs/spectrum.png" width="650">

## Placa

Una **Waveshare RP2350-PiZero** (HW_CONFIG 7) con 8 MB de PSRAM soldada, con [pico-bootLoader](https://github.com/PicoPlus-devel/pico-bootLoader). Va a 252 MHz y con el voltaje normal: sin overclock.

La imagen sale por HDMI, o por una pantalla ILI9341 si está conectada: [cableado y táctil](https://github.com/SolverTwins/pico-bootLoader-extra/blob/main/docs/SCREEN.md).

Hay dos programas. `picoSpectrum` da 60 imágenes por segundo, que admite cualquier pantalla, y de vez en cuando repite una. `picoSpectrum50` da 50, las mismas que hace el Spectrum, y el movimiento va fino; no todas las teles lo admiten.

**Jose lo ha probado en la RP2350-PiZero** (1 de enero de 2027) y va muy bien. Lo nuevo desde entonces, aquí debajo, solo se ha probado en el PC y en un simulador. La versión anterior, el [pico-zxspectrum de fruit-bat](https://github.com/fruit-bat/pico-zxspectrum) adaptado a esta placa, está en la rama `v0.9.6`.

## El ordenador solo

En la lista de juegos salen también los ordenadores. Arrancan sin juego, en su menú o en BASIC.

| Ordenador | ROM que necesita en la tarjeta |
|---|---|
| 48K, 128K | Ninguna: van en el programa |
| +2, 48K español, 128K español, +2 español, Inves Spectrum + | `plus2.rom`, `48es.rom`, `128es.rom`, `plus2es.rom`, `inves.rom` en `/BIOS/ZX` |
| +3 | `plus3.rom` en `/BIOS`. Sin probar |

Los que no tienen su ROM no salen en la lista. **About**, en los ajustes, enseña la máquina y quién ha hecho cada parte.

## Instalar

Copia los dos `.uf2` a `/emu/7` de la tarjeta de pico-bootLoader y añade a `/emu/computer.txt`:

```
picoSpectrum;zxspectrum;ZX Spectrum (60 Hz)
picoSpectrum50;zxspectrum50;ZX Spectrum (50 Hz)
```

## Archivos en la tarjeta

| Archivo | Dónde |
|---|---|
| Juegos: `.z80`, `.sna`, `.tap`, `.tzx` | `/zxspectrum`, en las carpetas que quieras |
| Discos del +3: `.dsk` | Igual. Necesitan `plus3.rom` (64 KB) en `/BIOS`. Sin probar |
| El mando de cada juego: `.cfg` | Junto al juego: [JoystickCfg.md](docs/JoystickCfg.md) |

## Mandos

| Mando | ZX Spectrum |
|---|---|
| Cruceta y botones | Lo que diga el `.cfg` del juego; sin él, un joystick Kempston |
| SELECT | Teclado en pantalla: la cruceta mueve y A pulsa. Caps y Sym se quedan fijos hasta pulsarlos otra vez |
| SELECT + ABAJO / ARRIBA | Guardar / cargar la partida |
| SELECT + START | Ajustes, y salir del juego |
| START + A | Imágenes por segundo |
| Teclado USB | Escribe como el del Spectrum; F12 abre los ajustes |

## Estado

En el PC arrancan 532 volcados y 147 cintas, y una partida guardada sigue con las mismas imágenes en todos. En el simulador de la placa: el menú, un juego, el teclado, los ajustes, una cinta y el programa de 50 Hz. No lleva ratón Kempston ni ULAplus.

Si algo falla, [abre un aviso](https://github.com/SolverTwins/pico-zxspectrum/issues) con el nombre del juego. No adjuntes juegos, por favor.

Cómo se compila, los créditos y la licencia: en el [README en inglés](README.md#building).

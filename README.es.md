# pico-zxspectrum

[In English](README.md)

El [pico-zxspectrum de fruit-bat](https://github.com/fruit-bat/pico-zxspectrum) (licencia MIT), adaptado a la Waveshare RP2350-PiZero y a pico-bootLoader. El emulador y el mérito son suyos.

<img src="docs/zxspectrum.png" width="400">

## Placa

Una **Waveshare RP2350-PiZero** (HW_CONFIG 7), con [pico-bootLoader](https://github.com/PicoPlus-devel/pico-bootLoader). Es la única placa en la que se ha probado. El código también compila para las placas HSTX de Frank, pero ahí no lo ha probado nadie todavía.

La imagen sale por HDMI, o por una pantalla ILI9341 si está conectada: [cableado y táctil](https://github.com/SolverTwins/pico-bootLoader-extra/blob/main/docs/SCREEN.es.md).

Va a 252 MHz y con el voltaje normal: sin overclock, y con la imagen estándar que admite cualquier pantalla.

## Instalar

1. Prepara la tarjeta con [pico-bootLoader](https://github.com/PicoPlus-devel/pico-bootLoader).
2. Lo más fácil es el paquete completo de [pico-bootLoader-extra](https://github.com/SolverTwins/pico-bootLoader-extra/releases): lleva este programa, su dibujo en el menú y un script de Windows que copia tus juegos a su carpeta.
3. A mano: copia el `.uf2` en `/emu/7` de la tarjeta y añade su línea a `/emu/computer.txt`:

```
picoZXSpectrum;zxspectrum;ZX Spectrum (60 Hz)
picoZXSpectrum50;zxspectrum50;ZX Spectrum (50 Hz)
```

## Qué cambia

- Arranca desde el boot loader, y usa mandos NES o SNES con cable y USB.
- Lee un archivo de teclas junto a cada juego: [JoystickCfg.md](pico-zxspectrum/docs/JoystickCfg.md).
- Las cintas se cargan solas.

## ¿Algo va mal?

[Abre una incidencia](https://github.com/SolverTwins/pico-zxspectrum/issues/new/choose) y di qué juego es, qué pasa y qué número sale con START + A. Cada programa tiene su propia lista, para ir arreglando los juegos uno a uno.

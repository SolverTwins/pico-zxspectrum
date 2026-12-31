#!/bin/bash
# build.sh : fruit-bat's ZX Spectrum for the RP2350-PiZero (HW_CONFIG 7) and
# pico-bootLoader, at 60 and 50 Hz. The first time it fetches the repositories it needs
# (repositories.txt) beside pico-zxspectrum and applies the changes in patches/.
# Needs PICO_SDK_PATH and PICO_PIO_USB_PATH.
set -e
cd "$(dirname "$0")"; d=$PWD
while read -r n url sha; do
    [ -d "$n/.git" ] && continue
    git clone -q "$url" "$n"; git -C "$n" checkout -q "$sha"
    [ ! -f "patches/$n.patch" ] || git -C "$n" apply --whitespace=nowarn "$d/patches/$n.patch"
    echo "$n"
done < repositories.txt
export PICO_EXTRAS_PATH=$d/pico-extras; mkdir -p build; cd build
cmake -DPICO_COPY_TO_RAM=0 -DPICO_PLATFORM=rp2350-arm-s -DPICO_BOARD=waveshare_rp2350_pizero -DPICO_PIO_USB_PATH="$PICO_PIO_USB_PATH" "$d/pico-zxspectrum"
make -j"$(nproc)" picoZXSpectrum
ls -l bin/hdmi/picoZXSpectrum*.uf2

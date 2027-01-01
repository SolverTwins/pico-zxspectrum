#!/bin/bash
# Run once: fetches pico_shared, pico_lib and tusb_xinput (Frank Hoedemakers) at the
# commits this program was built with, and applies the changes in patches/.
set -e
cd "$(dirname "$0")"
GH=https://github.com/PicoPlus-devel
get() { # name commit [patch]
    [ -e "$1/CMakeLists.txt" ] && { echo "$1 is there already"; return; }
    git clone -q "$GH/$1.git" "$1"
    git -C "$1" checkout -q "$2"
    [ -z "$3" ] || git -C "$1" apply --whitespace=nowarn "$PWD/patches/$3"
    echo "$1"
}
get pico_shared 29d5823522032e632e3eba44840c53cae4f79354 pico_shared.patch
get pico_lib 8bae8e44499f68515c811f49cbf1db58700a5080 pico_lib.patch
get tusb_xinput 8b4920c551898ebf6637ed866687f9f1b891d8df
echo "ready"

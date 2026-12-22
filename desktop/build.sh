#!/bin/sh
set -eu
cd "$(dirname "$0")/.."

out=build/fm338/desktop
if ! pkg-config --exists sdl2; then
    echo "The desktop build needs pkg-config and the SDL2 development files." >&2
    exit 1
fi
FM338=1 "${PYTHON:-python3}" tools/build.py --generate-only
mkdir -p "$out"

case "$(uname -s)" in
    Darwin) strip_unused=-Wl,-dead_strip ;;
    *) strip_unused=-Wl,--gc-sections ;;
esac

"${CC:-cc}" -std=gnu11 -Os -ffp-contract=off -ffunction-sections -fdata-sections \
    -DFM338=1 '-DFELUCCA_VERSION="DESKTOP"' \
    -Ibuild/fm338/gen -Ifirmware/src -Ifirmware/hal -Ifirmware/bsp/chip -Ifirmware/bsp/boards/fm1 \
    $(pkg-config --cflags sdl2) desktop/main.c "$strip_unused" $(pkg-config --libs sdl2) -lm \
    -o "$out/fm338"
echo "$out/fm338"

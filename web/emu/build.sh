#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments
# Felucca in the browser: the firmware's sources as the host tests build them (web/emu/felucca_web.c), compiled
# to WebAssembly with Emscripten, plus the page. After X0X's web/emu/build.sh (charlesvestal/fm1-x0x, GPL-3.0).
#   web/emu/build.sh   ->  build/emu/{index.html, worklet.js, felucca.wasm, fonts/}
# Run after one ./build.sh (build/gen: the tables, the fonts, the CC0 samples).
# -ffp-contract=off: no fused multiply-adds, as the host build. EMU_OPT replaces -O2, EMU_CFLAGS adds flags
# (EMU_CFLAGS=-msimd128: let the compiler vectorise; every browser with AudioWorklet has wasm SIMD).
# The page shows the version (FELUCCA_VERSION) marked "(preview)" before its release; EMU_PREVIEW=0 drops the mark.
set -e
cd "$(dirname "$0")/../.."
OUT=build
PRODUCT=Felucca
STORE=felucca-emu
if [ "${FM338:-0}" = 1 ]; then
    OUT=build/fm338
    PRODUCT=FM338
    STORE=fm338-emu
    VERSION=0.1
else
    VERSION=$(sed -n 's/^#define FELUCCA_VERSION "\([^"]*\)".*/\1/p' firmware/src/felucca.c | tail -n 1)
fi
[ -f "$OUT/gen/felucca_tables.h" ] || { echo "emu: generate headers first"; exit 1; }
command -v emcc >/dev/null 2>&1 || { echo "emu: no emcc (Emscripten)"; exit 1; }
mkdir -p "$OUT/emu/fonts"
# shellcheck disable=SC2086
emcc ${EMU_OPT:--O2} -ffp-contract=off -std=gnu99 -w ${EMU_CFLAGS:-} \
    "-DFM338=${FM338:-0}" "-DFELUCCA_VERSION=\"$VERSION\"" -I"$OUT/gen" -Ifirmware/src -Ifirmware/hal -Ifirmware/bsp/chip -Ifirmware/bsp/boards/fm1 \
    --no-entry -sSTANDALONE_WASM -sSTACK_SIZE=1048576 -sINITIAL_MEMORY=33554432 -sFILESYSTEM=0 \
    -o "$OUT/emu/felucca.wasm" web/emu/felucca_web.c
[ "${EMU_PREVIEW:-1}" = 0 ] && PREVIEW='' || PREVIEW=' (preview)'
sed -e "s/@VERSION@/$VERSION/g" -e "s/@PREVIEW@/$PREVIEW/g" \
    -e "s/@PRODUCT@/$PRODUCT/g" -e "s/@STORE@/$STORE/g" web/emu/index.html > "$OUT/emu/index.html"
if [ "${FM338:-0}" = 1 ]; then
    sed -i.bak '/<nav><a href="..\/installer\//d' "$OUT/emu/index.html"
    rm "$OUT/emu/index.html.bak"
    sed -i.bak 's|<!-- FM338_FLASH_MODULE -->|<script type="module" src="fm338_flash.js"></script>|' "$OUT/emu/index.html"
    rm "$OUT/emu/index.html.bak"
    cp web/emu/fm338_flash.js web/fm1ota.js web/fm1pkg.js "$OUT/emu/"
fi
cp web/emu/worklet.js "$OUT/emu/"
cp web/emu/fonts/DotGothic16-subset.woff web/emu/fonts/OFL.txt "$OUT/emu/fonts/"
if [ "${FM338:-0}" = 1 ]; then
    "${PYTHON:-python3}" tools/bundle_fm338_preview.py "$OUT/emu" "$OUT/FM338.html"
fi
echo "emu: $OUT/emu ($(wc -c < "$OUT/emu/felucca.wasm" | tr -d ' ') B wasm, $PRODUCT $VERSION)"

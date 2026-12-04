#!/bin/bash
# Regenerates every LVGL font used by the DFV display into ../src/fonts.
#
# Needs:  npm i -g lv_font_conv     pip install fonttools
#         Orbitron + Chakra Petch from github.com/google/fonts (ofl/orbitron, ofl/chakrapetch)
# Usage:  ORBITRON_VF="path/Orbitron[wght].ttf" CHAKRA="path/ChakraPetch-Medium.ttf" ./genfonts.sh
#
# Orbitron ships as a variable font -> static 500/700/900 instances are cut first.
# Orbitron has no italic -> make_oblique.py shears it 14 deg (same as a browser's
# faux italic) for the Odo/Trip labels. Orbitron has no "Δ" -> taken from Chakra Petch.
set -e
HERE="$(cd "$(dirname "$0")" && pwd)"
O="$HERE/../src/fonts"; T="$(mktemp -d)"
: "${ORBITRON_VF:?set ORBITRON_VF to Orbitron[wght].ttf}"; : "${CHAKRA:?set CHAKRA to ChakraPetch-Medium.ttf}"
for w in 500 700 900; do fonttools varLib.instancer "$ORBITRON_VF" wght=$w -o "$T/Orbitron-$w.ttf" -q; done
python3 "$HERE/make_oblique.py" "$T/Orbitron-500.ttf" "$T/Orbitron-500-obl.ttf" 0.25
python3 "$HERE/make_oblique.py" "$T/Orbitron-700.ttf" "$T/Orbitron-700-obl.ttf" 0.25

DIG=0x30-0x39
UP=0x20,0x41-0x5A
OPTS="--bpp 4 --format lvgl --no-compress --no-prefilter --force-fast-kern-format"
gen() { # name ttf size ranges
  lv_font_conv --font "$2" --size $3 -r "$4" $OPTS -o "$O/$1.c" --lv-font-name "$1" >/dev/null
  echo "$1"
}
gen orb_black_118 $T/Orbitron-900.ttf 118 $DIG
gen orb_black_84  $T/Orbitron-900.ttf  84 $DIG
gen orb_black_46  $T/Orbitron-900.ttf  46 $DIG,0x2D,0x2E
gen orb_black_28  $T/Orbitron-900.ttf  28 $UP,$DIG
gen orb_black_60  $T/Orbitron-900.ttf  60 $DIG,0x25
gen orb_bold_42   $T/Orbitron-700.ttf  42 $DIG,0x57,0x2212,0x2D,0x2E
gen orb_bold_37   $T/Orbitron-700.ttf  37 $DIG,0x2D,0x2E,0x3A
gen orb_bold_30   $T/Orbitron-700.ttf  30 $DIG,0x25,0x2D,0x2E,0x3A
gen orb_bold_27   $T/Orbitron-700.ttf  27 $DIG,0x2D,0x2E,0x2212,0x2B
gen orb_bold_26   $T/Orbitron-700.ttf  26 0x56,0x68,0x6B,0x6D
gen orb_bold_20   $T/Orbitron-700.ttf  20 $DIG,0x2D,0x2E
gen orb_bold_18   $T/Orbitron-700.ttf  18 $UP
gen orb_med_31    $T/Orbitron-500.ttf  31 $DIG,0x2D
gen orb_med_26    $T/Orbitron-500.ttf  26 0x56
gen orb_med_20    $T/Orbitron-500.ttf  20 0x2F,0x56,0x57,0x68,0x6B,0x6D
gen orb_med_19    $T/Orbitron-500.ttf  19 0x43,0xB0
gen orb_med_16    $T/Orbitron-500.ttf  16 0x41,0x43,0xB0
gen orb_med_14    $T/Orbitron-500.ttf  14 $UP
lv_font_conv --font $T/Orbitron-500.ttf -r $UP,$DIG,0x2D,0x6D --font "$CHAKRA" -r 0x394 --size 12 $OPTS \
  -o "$O/orb_med_12.c" --lv-font-name orb_med_12 >/dev/null; echo orb_med_12
gen orb_med_10    $T/Orbitron-500.ttf  10 $DIG
gen orb_medi_22   $T/Orbitron-500-obl.ttf 22 0x4F,0x54,0x64,0x69,0x6F,0x70,0x72
gen orb_boldi_27  $T/Orbitron-700-obl.ttf 27 $DIG,0x2D,0x2E
rm -r "$T"
# Arduino has no include path for "lvgl/lvgl.h" - point every font at <lvgl.h>
sed -i 's#include "lvgl/lvgl.h"#include "lvgl.h"#' "$O"/*.c

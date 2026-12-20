#!/bin/sh
# esh's Unix port with the ESP8266's limits (as port/esp32/components/esh
# sets them for the ESP8266), for run.sh and stack.sh: build-esh.sh [output]
# Built 32-bit like the board, the stack limited by $ESH_STACK_MAX if set.
OUT=${1:-./esh8266}
WRAP=$(cd "$(dirname "$0")" && pwd)/stackwrap.c
ESH=$(cd "${ESH_SRC:-$(dirname "$0")/../../../esh}" && pwd)
E=$(cd "${ESPUX:-$ESH/../espux}" && pwd)
cd "$ESH" || exit 1
case "$OUT" in /*) ;; *) OUT=$OLDPWD/$OUT ;; esac
# the sources as esh's Makefile lists them for its Unix build
SRC=$(make -s --no-print-directory --eval 'esh-src: ; @echo $(CORE_SRC) $(UNIX_SRC)' \
      esh-src ESPUX="$E") || exit 1
cc -m32 -Os -g -w -Wl,--wrap=esh_new -Iinclude -I"$E/include" \
   -DESH_LINE_MAX=128 -DESH_HIST_SIZE=512 -DESH_MAX_DEPTH=8 -DESH_MAX_NEST=16 \
   -DESH_CAPTURE_MAX=2048 -DESH_SCRIPT_MAX=8192 -DESH_MAX_FD=6 -DESH_MAX_BG=2 -DESH_COMPACT=1 \
   -o "$OUT" $SRC "$WRAP"

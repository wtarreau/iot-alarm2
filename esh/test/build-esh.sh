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
cc -m32 -Os -g -w -Wl,--wrap=sh_new -Iinclude -I"$E/include" \
   -DSH_LINE_MAX=128 -DSH_HIST_SIZE=512 -DSH_MAX_DEPTH=8 -DSH_MAX_NEST=16 \
   -DSH_CAPTURE_MAX=2048 -DSH_SCRIPT_MAX=8192 -DSH_MAX_FD=6 -o "$OUT" $SRC "$WRAP"

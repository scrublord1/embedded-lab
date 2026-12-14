#!/bin/sh
# Measure flash and RAM cost of the portable modules on ARM Cortex-M.
#
# Usage: tools/footprint.sh            (run from 01-ring-buffer-cli/)
# Needs: arm-none-eabi-gcc and arm-none-eabi-size (GNU Arm Embedded toolchain).
#
# Each module is compiled on its own with -Os, the usual release setting for
# MCU firmware. The figures are the module's own code and constant data;
# library calls (memcpy, memmove, vsnprintf) are linked from the C library
# and are not included. "stack" is the largest frame of any function in the
# module (from -fstack-usage). Control-block sizes are the RAM each instance
# needs besides the caller-provided buffers.
set -eu

CC=arm-none-eabi-gcc
SIZE=arm-none-eabi-size
OUT=$(mktemp -d)
trap 'rm -rf "$OUT"' EXIT

MODULES="src/ring_buffer.c src/line_editor.c src/tokenizer.c src/shell.c"

# Report the size of each control-block type by emitting one sized object per
# type and reading the symbol sizes back.
cat > "$OUT/sizes.c" <<'EOF'
#include "ring_buffer.h"
#include "line_editor.h"
#include "shell.h"
ring_buffer_t size_ring_buffer_t;
line_editor_t size_line_editor_t;
shell_t size_shell_t;
EOF

for cpu in cortex-m0plus cortex-m4; do
    flags="-mcpu=$cpu -mthumb -Os -std=c99 -ffunction-sections -fdata-sections -fstack-usage -Iinclude"
    echo "== $cpu, -Os =="
    printf '%-16s %8s %8s %8s %8s\n' module text data bss stack
    total=0
    for src in $MODULES; do
        obj="$OUT/$(basename "$src" .c).o"
        # shellcheck disable=SC2086
        $CC $flags -c "$src" -o "$obj"
        frame=$(awk -F'\t' '$2 > max { max = $2 } END { print max + 0 }' "${obj%.o}.su")
        # shellcheck disable=SC2046
        set -- $($SIZE "$obj" | tail -n 1)
        printf '%-16s %8s %8s %8s %8s\n' "$(basename "$src" .c)" "$1" "$2" "$3" "$frame"
        total=$((total + $1))
    done
    printf '%-16s %8s\n' total "$total"
    # shellcheck disable=SC2086
    $CC $flags -fno-common -c "$OUT/sizes.c" -o "$OUT/sizes.o"
    arm-none-eabi-nm -S "$OUT/sizes.o" | while read -r _addr hex _type name; do
        printf 'sizeof(%s) = %d bytes\n' "${name#size_}" "0x$hex"
    done
    echo
done

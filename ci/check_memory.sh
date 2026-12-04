#!/bin/sh
# Every C app is loaded at 2000:8000 and keeps its stack at 2000:FFF0.
# Fail if code + data + bss of any app grows past 0xFC00 (1 KB for the stack).
set -eu
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
LIMIT=$((0xFC00))
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT
status=0
for o in "$ROOT"/c_src/build/*.o; do
    ld -m elf_i386 --no-warn-rwx-segments -T "$ROOT/c_src/gmu16.ld" --oformat elf32-i386 -o "$TMP/app.elf" "$o"
    end=$(nm "$TMP/app.elf" | awk '$3 == "__bss_end" { print $1 }')
    [ -n "$end" ] || end=$(nm "$TMP/app.elf" | sort | tail -1 | cut -d' ' -f1)
    used=$((0x$end))
    name=$(basename "$o" .o)
    if [ "$used" -gt "$LIMIT" ]; then
        printf 'FAIL %-10s ends at 0x%04X (limit 0x%04X)\n' "$name" "$used" "$LIMIT"
        status=1
    else
        printf 'ok   %-10s ends at 0x%04X, %5d bytes left for the stack\n' "$name" "$used" $((0xFFF0 - used))
    fi
done
exit $status

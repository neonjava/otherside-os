#!/bin/sh
# OtherSide OS 5.0 build - no root needed (uses mtools instead of loop mounts).
# Rebuilds the kernel and C apps (including DESKTOP.BIN) and installs them
# into the existing floppy images.
set -eu
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
cd "$ROOT"

for tool in nasm gcc ld mcopy; do
    command -v "$tool" >/dev/null || { echo "Missing tool: $tool" >&2; exit 1; }
done

echo ">>> Assembling kernel..."
(cd source && nasm -O0 -w+orphan-labels -f bin -o kernel.bin kernel.asm)

echo ">>> Building C applications..."
sh c_src/build-c-linux.sh >/dev/null

for img in disk_images/gmuos.flp disk_images/mikeos.flp browser_vm/gmu-browser.flp; do
    [ -f "$img" ] || continue
    mcopy -o -i "$img" source/kernel.bin ::KERNEL.BIN
    for bin in c_src/build/*.BIN; do
        mcopy -o -i "$img" "$bin" ::"$(basename "$bin")"
    done
    echo ">>> Updated $img"
done

echo ">>> Done. Run: ./run-otherside.sh"

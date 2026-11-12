#!/bin/sh
# Create a separate Debian browser disk for the YOUTUBE command in GMU OS.
set -eu

ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
VM_DIR="$ROOT/browser_vm"
BASE="$VM_DIR/debian-13-generic-amd64.qcow2"
DISK="$VM_DIR/browser.qcow2"
SEED="$VM_DIR/seed.iso"
FLOPPY="$VM_DIR/gmu-browser.flp"
IMAGE_URL=https://cloud.debian.org/images/cloud/trixie/latest/debian-13-generic-amd64.qcow2

for tool in curl qemu-img xorriso nasm mcopy; do
    command -v "$tool" >/dev/null || { echo "Missing tool: $tool" >&2; exit 1; }
done

if [ ! -f "$BASE" ]; then
    until curl -fsSL -C - --retry 5 --speed-limit 10000 --speed-time 20 -o "$BASE.part" "$IMAGE_URL"; do echo "Download interrupted, resuming..." >&2; sleep 2; done
    mv "$BASE.part" "$BASE"
fi

if [ ! -f "$DISK" ]; then
    cp "$BASE" "$DISK"
    qemu-img resize "$DISK" 12G
fi

if [ ! -f "$SEED" ]; then
    xorriso -as mkisofs -quiet -V cidata -o "$SEED" \
        "$VM_DIR/user-data" "$VM_DIR/meta-data"
fi


cp "$ROOT/disk_images/gmuos.flp" "$FLOPPY"


echo "Ready. Run: $VM_DIR/run.sh"
echo 'Boot GMU OS, open its command line, and type BOOTDEBIAN.'
echo 'The first browser boot installs packages and may take several minutes.'

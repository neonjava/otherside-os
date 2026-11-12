#!/bin/sh
set -eu
VM_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)

for file in "$VM_DIR/gmu-browser.flp" "$VM_DIR/browser.qcow2" "$VM_DIR/seed.iso"; do
    test -f "$file" || { echo "Missing $file; run browser_vm/prepare.sh first" >&2; exit 1; }
done

if [ -r /dev/kvm ] && [ -w /dev/kvm ]; then
    ACCEL=kvm
    CPU=host
else
    ACCEL=tcg
    CPU=max
    echo 'KVM is unavailable; YouTube playback may be slow under software emulation.' >&2
fi

exec qemu-system-x86_64 \
    -machine "pc,accel=$ACCEL" -cpu "$CPU" -m 4096 -smp 2 \
    -drive "if=floppy,format=raw,file=$VM_DIR/gmu-browser.flp" \
    -drive "if=ide,format=qcow2,file=$VM_DIR/browser.qcow2" \
    -drive "if=ide,media=cdrom,format=raw,readonly=on,file=$VM_DIR/seed.iso" \
    -boot order=a -vga std \
    -netdev user,id=net0 -device e1000,netdev=net0 \
    -audiodev pa,id=audio0 -device intel-hda -device hda-duplex,audiodev=audio0 \
    -serial mon:stdio

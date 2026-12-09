#!/usr/bin/env bash
# Build disk_images/otherside-usb.img: a USB stick image that boots
# OtherSide OS on old BIOS PCs *and* on modern UEFI-only PCs.
#
#   LBA 0 ..... 2879   the normal 1.44 MB floppy image (FAT12, MikeOS boot
#                      sector) - BIOS PCs boot this directly
#   MBR bytes 446-509  one partition entry: an EFI system partition
#                      (the FAT12 header is hidden so UEFI looks for it)
#   LBA 4096 ..        EFI system partition with ReBIOS as
#                      EFI/BOOT/BOOTX64.EFI. UEFI firmware starts it, it runs
#                      SeaBIOS + an emulated VGA under VT-x and then boots the
#                      floppy part of this same stick like a BIOS would.
#
# The boot sector from source/bootload/bootload.asm is small enough (< 446
# bytes) to share LBA 0 with the partition table.
#
# usage: ./make-usb.sh          then: sudo dd if=disk_images/otherside-usb.img of=/dev/sdX bs=1M conv=fsync
# needs: nasm, mtools, mkfs.fat (dosfstools), curl or a cached rebios.efi
set -euo pipefail
cd "$(dirname "$0")"

REBIOS_VER=v0.14.4
REBIOS_SHA=860692798458925112b7dd46d5786d71d911c6ec1c96f7e674d64a5695268ff5
CACHE=${XDG_CACHE_HOME:-$HOME/.cache}/otherside
OUT=disk_images/otherside-usb.img
ESP_START=4096                 # sectors (2 MiB)
ESP_SIZE=65536                 # sectors (32 MiB)

mkdir -p "$CACHE"
efi="$CACHE/rebios-$REBIOS_VER.efi"
if [ ! -f "$efi" ] || ! echo "$REBIOS_SHA  $efi" | sha256sum -c --quiet - 2>/dev/null; then
    echo ">>> Downloading ReBIOS $REBIOS_VER"
    curl -fL -o "$efi.part" "https://github.com/ReBIOS-Project/ReBIOS/releases/download/$REBIOS_VER/rebios.efi"
    echo "$REBIOS_SHA  $efi.part" | sha256sum -c --quiet -
    mv "$efi.part" "$efi"
fi

tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

echo ">>> Boot sector"
nasm -f bin -o "$tmp/boot.bin" source/bootload/bootload.asm
python3 - "$tmp/boot.bin" <<'EOF'
import sys
d = open(sys.argv[1], "rb").read()
assert len(d) == 512 and d[510:] == b"\x55\xaa"
assert not any(d[446:510]), "boot sector code reaches the partition table"
EOF

echo ">>> EFI system partition (ReBIOS)"
mkfs.fat -F 16 -n OTHERSIDE -C "$tmp/esp.img" $((ESP_SIZE / 2)) >/dev/null
mmd -i "$tmp/esp.img" ::/EFI ::/EFI/BOOT
mcopy -i "$tmp/esp.img" "$efi" ::/EFI/BOOT/BOOTX64.EFI
printf 'OtherSide OS USB stick.\r\nEFI/BOOT/BOOTX64.EFI is ReBIOS %s (GPLv3,\r\nhttps://github.com/ReBIOS-Project/ReBIOS): it gives UEFI-only PCs a\r\nlegacy BIOS so they can boot the OS at the start of this stick.\r\n' \
    "$REBIOS_VER" > "$tmp/README.TXT"
mcopy -i "$tmp/esp.img" "$tmp/README.TXT" ::/README.TXT

echo ">>> Assembling $OUT"
rm -f "$OUT"
cp disk_images/gmuos.flp "$OUT"
dd if="$tmp/boot.bin" of="$OUT" bs=446 count=1 conv=notrunc status=none   # code + BPB only
truncate -s $(( (ESP_START + ESP_SIZE) * 512 )) "$OUT"
dd if="$tmp/esp.img" of="$OUT" bs=512 seek=$ESP_START conv=notrunc status=none
python3 - "$OUT" $ESP_START $ESP_SIZE <<'EOF'
import struct, sys
path, start, size = sys.argv[1], int(sys.argv[2]), int(sys.argv[3])
entry = struct.pack("<B3sB3sII", 0x00, b"\xfe\xff\xff", 0xEF, b"\xfe\xff\xff", start, size)
with open(path, "r+b") as f:
    # UEFI firmware that sees a valid FAT header at LBA 0 treats the whole
    # stick as one "superfloppy" and never looks at the partition table.
    # Hide the header: the MikeOS boot sector only uses SectorsPerTrack,
    # Sides and RootDirEntries, and the kernel and apps use the fixed
    # 1.44 MB layout, so they don't mind.
    f.seek(11); f.write(b"\0\0")          # BytesPerSector
    f.seek(16); f.write(b"\0")            # NumberOfFats
    f.seek(54); f.write(b"        ")      # "FAT12   " type string
    f.seek(446)
    f.write(entry + bytes(48) + b"\x55\xaa")
EOF
echo ">>> Done: $OUT ($(du -h "$OUT" | cut -f1))"
echo "    write it with: sudo dd if=$OUT of=/dev/sdX bs=1M conv=fsync"

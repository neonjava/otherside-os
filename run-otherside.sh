#!/bin/sh
# Boot OtherSide OS in QEMU (PC speaker + Sound Blaster 16 + mouse).
#
#   ./run-otherside.sh      normal window; resize/maximise it and the
#                           screen scales to fit
#   ./run-otherside.sh -f   start in full screen (Ctrl+Alt+F toggles)
#
# On the desktop the mouse is absolute (vmmouse): it just follows your
# pointer, no grabbing needed. If QEMU ever grabs it, Ctrl+Alt+G releases it.
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)

FULL=off
[ "${1:-}" = "-f" ] && FULL=on

qemu-system-i386 -m 16 -rtc base=localtime \
    -audiodev pipewire,id=audio0 -device sb16,audiodev=audio0 \
    -machine pcspk-audiodev=audio0 \
    -drive file="$ROOT/disk_images/gmuos.flp",format=raw,if=floppy \
    -machine vmport=on \
    -display gtk,zoom-to-fit=on,full-screen=$FULL \
    -name "OtherSide OS"

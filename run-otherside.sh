#!/bin/sh
# Boot OtherSide OS in QEMU (PC speaker + Sound Blaster 16 + mouse + camera).
#
#   ./run-otherside.sh              normal window; resize/maximise it and the
#                                   screen scales to fit
#   ./run-otherside.sh -f           start in full screen (Ctrl+Alt+F toggles)
#   ./run-otherside.sh --no-camera  don't start the webcam bridge
#   CAMERA=/dev/video2 ./run-otherside.sh   use another webcam
#   CAMERA=test ./run-otherside.sh          moving test pattern instead
#
#   SCREEN=test ./run-otherside.sh          fake desktop for the PC Screen app
#
# Host link: hostlink/hostlink.py shares a 256 KB memory file with the guest
# (QEMU ivshmem PCI device) and feeds it the webcam (Camera app), your real
# desktop (PC Screen app, asks permission once) and YouTube (YouTube app,
# needs yt-dlp; sound plays on the PC). Nothing runs unless that app is open.
# Photos / paintings are saved to ~/Pictures/OtherSide.
#
# On the desktop the mouse is absolute (vmmouse): it just follows your
# pointer, no grabbing needed. If QEMU ever grabs it, Ctrl+Alt+G releases it.
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)

FULL=off
CAM=on
for a in "$@"; do
    case "$a" in
        -f|--full|--fullscreen) FULL=on ;;
        --no-camera) CAM=off ;;
    esac
done

LINK_DIR=${XDG_RUNTIME_DIR:-/tmp}
LINK="$LINK_DIR/otherside-link-$(id -u)"
BRIDGE_PID=
LINK_ARGS=

if [ "$CAM" = on ] && command -v python3 >/dev/null && command -v ffmpeg >/dev/null &&
   python3 -c 'import numpy' 2>/dev/null; then
    rm -f "$LINK"
    python3 "$ROOT/hostlink/hostlink.py" "$LINK" "${CAMERA:-/dev/video0}" "${SCREEN:-portal}" &
    BRIDGE_PID=$!
    n=0
    while [ ! -s "$LINK" ] && [ $n -lt 50 ]; do sleep 0.1; n=$((n + 1)); done
    LINK_ARGS="-object memory-backend-file,id=hostlink,size=256K,mem-path=$LINK,share=on -device ivshmem-plain,memdev=hostlink"
elif [ "$CAM" = on ]; then
    echo "Host link disabled (needs python3, numpy and ffmpeg)." >&2
fi

cleanup() { [ -n "$BRIDGE_PID" ] && kill "$BRIDGE_PID" 2>/dev/null; rm -f "$LINK"; }
trap cleanup EXIT INT TERM

# shellcheck disable=SC2086
qemu-system-i386 -m 16 -rtc base=localtime \
    -audiodev pipewire,id=audio0 -device sb16,audiodev=audio0 \
    -machine pcspk-audiodev=audio0 \
    -drive file="$ROOT/disk_images/gmuos.flp",format=raw,if=floppy \
    -machine vmport=on \
    $LINK_ARGS \
    -display gtk,zoom-to-fit=on,full-screen=$FULL \
    -name "OtherSide OS 5.3"

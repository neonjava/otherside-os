#!/usr/bin/env python3
"""OtherSide OS host link: real webcam -> 16-bit guest, snapshots -> host.

QEMU exposes a small shared-memory file to the guest as an ivshmem PCI
device. This bridge fills it with live webcam frames (320x200, RGB332,
error-diffusion dithered by ffmpeg) and saves pictures the guest asks
for (camera snapshots, Paint drawings) as PNGs on the host.

The camera is only opened while a guest app is actually asking for frames
(the guest bumps a heartbeat counter), so the webcam light is off the rest
of the time.

Shared memory layout (128 KB, little endian):
  0x0000  "OSCAM1\\0\\0"  magic
  0x0008  u32 frame sequence (bumped after each complete frame)
  0x000C  u16 width, u16 height (320, 200)
  0x0010  u32 status: 0 idle, 1 live, 2 error
  0x0014  u32 bridge heartbeat
  0x0020  char[32] camera name / error message
  -- written by the guest --
  0x0040  u32 want      (guest heartbeat while it wants camera frames)
  0x0044  u32 save_req  (guest increments to ask for a save)
  0x0048  u32 flags     (bit 0: mirror)
  0x004C  u32 save_kind (0 camera photo, 1 paint)
  -- written by the host --
  0x0050  u32 save_done (= save_req once saved)
  0x0054  u32 saved count
  0x0060  char[32] saved file name
  0x1000  live frame, 64000 bytes (RGB332 indices)
  0x10000 picture to save, 64000 bytes (palette indices)
  0x1FA00 its palette, 256 x RGB (6-bit VGA values)

usage: hostlink.py SHMFILE [VIDEODEV]
"""
import datetime
import mmap
import os
import shutil
import struct
import subprocess
import sys
import threading
import time

import numpy as np

SIZE = 128 * 1024
W, H = 320, 200
FRAME = W * H
OFF_FRAME = 0x1000
OFF_SAVE = 0x10000
OFF_PAL = 0x1FA00

# indices 1, 2, 5, 6 are reserved for the guest's UI colours: move them to
# their nearest neighbour in RGB332 (only the darkest blues are affected)
LUT = np.arange(256, dtype=np.uint8)
LUT[1], LUT[2], LUT[5], LUT[6] = 0, 3, 4, 7

shm_path = sys.argv[1]
device = sys.argv[2] if len(sys.argv) > 2 else "/dev/video0"
out_dir = os.path.join(os.path.expanduser("~"), "Pictures", "OtherSide")

fd = os.open(shm_path, os.O_RDWR | os.O_CREAT, 0o600)
os.ftruncate(fd, SIZE)
m = mmap.mmap(fd, SIZE)
m[0:0x60] = bytes(0x60)
m[0:8] = b"OSCAM1\0\0"
struct.pack_into("<HH", m, 12, W, H)


def u32(off):
    return struct.unpack_from("<I", m, off)[0]


def put32(off, v):
    struct.pack_into("<I", m, off, v & 0xFFFFFFFF)


def message(s):
    b = s.encode("ascii", "replace")[:31]
    m[0x20:0x40] = b + bytes(32 - len(b))


def camera_name():
    try:
        name = open(f"/sys/class/video4linux/{os.path.basename(device)}/name").read().strip()
        return name.split(":")[0].strip() or "Webcam"
    except OSError:
        return "Webcam"


class Camera:
    def __init__(self):
        self.proc = None
        self.thread = None
        self.seq = 0

    def start(self):
        src = ["-re", "-f", "lavfi", "-i", "testsrc2=size=640x480:rate=20"] if device == "test" \
            else ["-f", "v4l2", "-i", device]
        if device != "test" and not os.path.exists(device):
            put32(0x10, 2)
            message("No camera found on host")
            return False
        cmd = ["ffmpeg", "-loglevel", "error", "-nostdin",
               *src,
               "-vf", "scale=320:200:flags=bicubic:sws_dither=ed,format=rgb8",
               "-r", "20", "-f", "rawvideo", "-"]
        self.proc = subprocess.Popen(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        self.thread = threading.Thread(target=self.pump, args=(self.proc,), daemon=True)
        self.thread.start()
        message("Test pattern" if device == "test" else camera_name())
        return True

    def pump(self, proc):
        got = False
        while True:
            buf = proc.stdout.read(FRAME)
            if not buf or len(buf) < FRAME:
                break
            img = LUT[np.frombuffer(buf, np.uint8).reshape(H, W)]
            if u32(0x48) & 1:
                img = img[:, ::-1]
            m[OFF_FRAME:OFF_FRAME + FRAME] = img.tobytes()
            self.seq += 1
            put32(0x08, self.seq)
            if not got:
                put32(0x10, 1)
                got = True
        if self.proc is proc:            # died on its own (busy, unplugged)
            err = proc.stderr.read().decode(errors="replace").strip().splitlines()
            put32(0x10, 2)
            message("Camera busy" if any("busy" in e.lower() for e in err) else "Camera error")
            self.proc = None

    def stop(self):
        p, self.proc = self.proc, None
        if p:
            p.terminate()
            try:
                p.wait(2)
            except subprocess.TimeoutExpired:
                p.kill()
        put32(0x10, 0)


def save_picture():
    kind = u32(0x4C)
    idx = np.frombuffer(m[OFF_SAVE:OFF_SAVE + FRAME], np.uint8)
    pal = np.frombuffer(m[OFF_PAL:OFF_PAL + 768], np.uint8).reshape(256, 3)
    pal = (pal.astype(np.uint16) * 255 // 63).astype(np.uint8)
    rgb = pal[idx].reshape(H, W, 3)
    os.makedirs(out_dir, exist_ok=True)
    stamp = datetime.datetime.now().strftime("%Y%m%d_%H%M%S")
    name = f"{'paint' if kind == 1 else 'photo'}_{stamp}.png"
    path = os.path.join(out_dir, name)
    # 2x, 4:3 like the real VGA screen
    subprocess.run(["ffmpeg", "-loglevel", "error", "-y", "-f", "rawvideo", "-pix_fmt", "rgb24",
                    "-s", f"{W}x{H}", "-i", "-", "-vf", "scale=640:480:flags=neighbor", path],
                   input=rgb.tobytes(), check=False)
    put32(0x54, u32(0x54) + 1)
    b = name.encode()[:31]
    m[0x60:0x80] = b + bytes(32 - len(b))
    print(f"hostlink: saved {path}", flush=True)


def main():
    cam = Camera()
    last_want, want_seen, beat = u32(0x40), 0.0, 0
    retry_at = 0.0
    done = u32(0x44)
    put32(0x50, done)
    if not shutil.which("ffmpeg"):
        print("hostlink: ffmpeg not found, camera disabled", file=sys.stderr)
    while True:
        now = time.monotonic()
        beat += 1
        put32(0x14, beat)

        w = u32(0x40)
        if w != last_want:
            last_want, want_seen = w, now
        active = now - want_seen < 1.5
        if active and cam.proc is None and now >= retry_at:
            cam.start()
            retry_at = now + 3
        elif not active and cam.proc is not None:
            cam.stop()
        elif not active:
            put32(0x10, 0)

        req = u32(0x44)
        if req != done:
            try:
                save_picture()
            except Exception as e:  # never kill the bridge over a bad save
                print(f"hostlink: save failed: {e}", file=sys.stderr)
            done = req
            put32(0x50, done)
        time.sleep(0.05)


try:
    main()
except KeyboardInterrupt:
    pass

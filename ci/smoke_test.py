#!/usr/bin/env python3
"""Boot OtherSide OS headless in QEMU and check that it really works.

  1. the graphical desktop comes up (320x200 VGA, colourful)
  2. the host link works: open the Camera app with the bridge's moving test
     pattern and check that live frames reach the 16-bit guest

usage: ci/smoke_test.py FLOPPY OUTDIR
Needs qemu-system-i386, python3-numpy, python3-pil, ffmpeg.
"""
import json
import os
import socket
import subprocess
import sys
import tempfile
import time

import numpy as np
from PIL import Image

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
floppy, out = sys.argv[1], sys.argv[2]
os.makedirs(out, exist_ok=True)
tmp = tempfile.mkdtemp(prefix="otherside-ci-")
shm = os.path.join(tmp, "link")
procs = []


def fail(msg):
    print(f"FAIL: {msg}", flush=True)
    for p in procs:
        p.kill()
    sys.exit(1)


def free_port():
    s = socket.socket()
    s.bind(("127.0.0.1", 0))
    port = s.getsockname()[1]
    s.close()
    return port


bridge = subprocess.Popen([sys.executable, os.path.join(ROOT, "hostlink", "hostlink.py"), shm, "test", "test"])
procs.append(bridge)
for _ in range(50):
    if os.path.exists(shm) and os.path.getsize(shm) > 0:
        break
    time.sleep(0.1)
else:
    fail("host bridge did not create its shared memory")

port = free_port()
qemu = subprocess.Popen(["qemu-system-i386", "-m", "16", "-display", "none", "-machine", "vmport=on",
                         "-object", f"memory-backend-file,id=hostlink,size=256K,mem-path={shm},share=on",
                         "-device", "ivshmem-plain,memdev=hostlink",
                         "-drive", f"file={floppy},format=raw,if=floppy",
                         "-qmp", f"tcp:127.0.0.1:{port},server,nowait"])
procs.append(qemu)
for _ in range(100):
    try:
        sock = socket.create_connection(("127.0.0.1", port))
        break
    except OSError:
        time.sleep(0.1)
else:
    fail("could not connect to QEMU")
f = sock.makefile("rw")
f.readline()


def cmd(name, args=None):
    m = {"execute": name}
    if args is not None:
        m["arguments"] = args
    f.write(json.dumps(m) + "\n")
    f.flush()
    while True:
        r = json.loads(f.readline())
        if "return" in r or "error" in r:
            return r


def shot(name):
    ppm = os.path.join(tmp, name + ".ppm")
    cmd("screendump", {"filename": ppm})
    for _ in range(20):
        if os.path.exists(ppm) and os.path.getsize(ppm) > 0:
            break
        time.sleep(0.1)
    time.sleep(0.2)
    im = Image.open(ppm).convert("RGB")
    if im.size == (640, 400):              # mode 13h is double-scanned
        im = im.resize((320, 200), Image.NEAREST)
    im.resize((640, 400), Image.NEAREST).save(os.path.join(out, name + ".png"))
    return im


def pixels(im, box=None):
    return np.asarray(im.crop(box) if box else im, dtype=np.uint8).reshape(-1, 3)


def colours(im, box=None):
    return len(np.unique(pixels(im, box), axis=0))


def point(x, y):
    cmd("input-send-event", {"events": [
        {"type": "abs", "data": {"axis": "x", "value": x * 32767 // 319}},
        {"type": "abs", "data": {"axis": "y", "value": y * 32767 // 199}}]})


def button(down):
    cmd("input-send-event", {"events": [{"type": "btn", "data": {"down": down, "button": "left"}}]})


def double_click():
    button(True); time.sleep(0.03); button(False); time.sleep(0.08)
    button(True); time.sleep(0.03); button(False)


cmd("qmp_capabilities")

# 1. desktop
t0 = time.time()
while True:
    im = shot("desktop")
    graphics = im.size == (320, 200)          # text mode dumps as 720x400
    if graphics and colours(im) > 12:
        break
    if time.time() - t0 > 90:
        fail(f"desktop did not appear (screen {im.size}, {colours(im)} colours)")
    time.sleep(1)
print(f"ok: desktop is up after {time.time() - t0:.0f} s ({colours(im)} colours)", flush=True)

# 2. camera app through the host link (icon: 3rd column, 1st row)
time.sleep(5)
point(160, 15)
time.sleep(0.3)
double_click()
t0 = time.time()
tries = 1
body = (0, 20, 320, 170)
while True:
    time.sleep(1.5)
    a = shot("camera")
    time.sleep(0.7)
    b = shot("camera2")
    changed = int((pixels(a, body) != pixels(b, body)).any(axis=1).sum())
    if colours(a, body) > 30 and changed > 2000:
        break
    if colours(a, body) <= 30 and changed == 0 and tries < 4 and a.getpixel((5, 195)) == b.getpixel((5, 195)):
        double_click()                         # still on the desktop: try again
        tries += 1
    if time.time() - t0 > 60:
        fail(f"no live video in the Camera app ({colours(a, body)} colours, {changed} pixels changed)")
print(f"ok: live video reaches the guest ({changed} pixels changed between frames)", flush=True)

cmd("send-key", {"keys": [{"type": "qcode", "data": "esc"}]})
time.sleep(3)
im = shot("back")
if im.size != (320, 200):
    fail("did not return to the desktop after closing the Camera")
print("ok: back on the desktop", flush=True)
for p in procs:
    p.kill()
print("PASS")

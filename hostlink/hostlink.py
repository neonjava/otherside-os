#!/usr/bin/env python3
"""OtherSide OS host link: the 16-bit guest's window to the real world.

QEMU exposes a shared-memory file to the guest as an ivshmem PCI device.
This bridge fills it with live video and does the jobs a real-mode OS
can't do on its own:

  source 0  Camera   webcam frames (RGB332, error-diffusion dithered)
  source 1  Screen   your real desktop (xdg-desktop-portal + PipeWire),
                     zoomable, optional click-through remote control
  source 2  Tube     YouTube search + playback (yt-dlp + ffmpeg); the
                     sound plays on the host
  source 3  Web      a real Chromium (headless, mobile layout) streamed
                     with the DevTools screencast; clicks/keys/scroll go back

It also saves pictures the guest sends (camera photos, Paint) as PNGs.

A source only runs while a guest app keeps bumping the "want" heartbeat,
so the webcam / screen capture stop as soon as the app closes.

Shared memory layout (256 KB, little endian):
  0x0000  "OSCAM2\\0\\0"  magic
  0x0008  u32 frame sequence (bumped after each complete frame)
  0x000C  u16 width, u16 height (320, 200)
  0x0010  u32 status: 0 idle, 1 live, 2 error
  0x0014  u32 bridge heartbeat
  0x0018  u32 palette mode: 0 = fixed RGB332, 1 = per-frame palette
          (indices 16..135, 120 colours stored at the frame's palette slot)
  0x0020  char[32] camera name / error message
  -- guest --
  0x0040  u32 want      (guest heartbeat while it wants frames)
  0x0044  u32 save_req  (guest increments to ask for a save)
  0x0048  u32 flags     (bit 0: mirror)
  0x004C  u32 save_kind (0 camera photo, 1 paint)
  -- host --
  0x0050  u32 save_done (= save_req once saved)
  0x0054  u32 saved count
  0x0060  char[32] saved file name
  -- guest --
  0x0080  u32 source (0 camera, 1 screen, 2 tube, 3 web)
  0x0084  u32 cmd_seq, 0x0088 cmd, 0x008C a1, 0x0090 a2, 0x0094 a3
  0x00B0  char[48] text argument (search query, URL, typed text)
  commands: 1-6 tube, 20-22 screen, 30 go to URL/search, 31 mouse x y
  buttons, 32 scroll, 33 type text, 34 key, 35 back, 36 forward,
  37 reload, 38 home, 39 stop
  -- host --
  0x0100  u32 cmd_done (= cmd_seq once handled)
  0x0104  u32 tube state: 0 idle 1 searching 2 results 3 loading
                          4 playing 5 paused 6 ended 7 error
  0x0108  u32 number of results
  0x010C  u32 position (s)      0x0110 u32 duration (s)
  0x0114  u32 results sequence
  0x0118  u32 screen zoom (1 = whole screen)
  0x011C  u32 screen flags (bit 0: remote control available)
  0x0120  u32 injected clicks (guest ignores clicks right after one)
  0x0124  u16 host screen w, h
  0x0128  u32 web flags (bit 0 loading, 1 can go back, 2 can go forward)
  0x012C  u32 web page sequence (bumped when the URL/title changes)
  0x0130  u32 web scroll position, 0x0134 visible part (both per mille)
  0x0140  char[64] now playing / screen name / page title
  0x0200  10 results x 128: title[80] channel[32] duration[16]
          (web: char[128] current URL)
  0x01000 frame slot 0 (64000) + palette 0x10C00 (120 x RGB, 6-bit)
  0x11000 picture to save (64000) + palette 0x20C00 (256 x RGB, 6-bit)
  0x21000 10 thumbnails, 64x36 RGB332
  0x27000 frame slot 1 (64000) + palette 0x36C00

usage: hostlink.py SHMFILE [VIDEODEV|test] [SCREEN: portal|test]
"""
import datetime
import fcntl
import json
import mmap
import os
import queue
import shutil
import signal
import struct
import subprocess
import sys
import threading
import time
import unicodedata
import urllib.parse
import urllib.request

import numpy as np

SIZE = 256 * 1024
W, H = 320, 200
FRAME = W * H
SLOTS = (0x1000, 0x27000)
PAL_IN_SLOT = 0xFC00
OFF_SAVE = 0x11000
OFF_SAVE_PAL = 0x20C00
OFF_THUMBS = 0x21000
TW, TH = 64, 36
NRES = 10
NCOL = 120                      # adaptive colours per frame
BASE = 16                       # first adaptive palette index

SRC_CAMERA, SRC_SCREEN, SRC_TUBE, SRC_WEB = 0, 1, 2, 3

# Camera: indices 1, 2, 5, 6 are reserved for the guest's UI colours; move
# them to their nearest neighbour in RGB332 (only the darkest blues).
LUT = np.arange(256, dtype=np.uint8)
LUT[1], LUT[2], LUT[5], LUT[6] = 0, 3, 4, 7

shm_path = sys.argv[1]
device = sys.argv[2] if len(sys.argv) > 2 else "/dev/video0"
screen_mode = sys.argv[3] if len(sys.argv) > 3 else os.environ.get("SCREEN", "portal")
out_dir = os.path.join(os.path.expanduser("~"), "Pictures", "OtherSide")
cfg_dir = os.path.join(os.environ.get("XDG_CONFIG_HOME", os.path.expanduser("~/.config")), "otherside")

fd = os.open(shm_path, os.O_RDWR | os.O_CREAT, 0o600)
os.ftruncate(fd, SIZE)
m = mmap.mmap(fd, SIZE)
m[0:0x1000] = bytes(0x1000)
m[0:8] = b"OSCAM2\0\0"
struct.pack_into("<HH", m, 12, W, H)


def log(*a):
    print("hostlink:", *a, file=sys.stderr, flush=True)


def u32(off):
    return struct.unpack_from("<I", m, off)[0]


def put32(off, v):
    struct.pack_into("<I", m, off, int(v) & 0xFFFFFFFF)


def put_str(off, size, s):
    b = ascii_text(s).encode("ascii")[:size - 1]
    m[off:off + size] = b + bytes(size - len(b))


def ascii_text(s):
    s = unicodedata.normalize("NFKD", str(s))
    s = s.replace("’", "'").replace("“", '"').replace("”", '"')
    return "".join(c for c in s if 32 <= ord(c) < 127)


def message(s):
    put_str(0x20, 32, s)


# ------------------------------------------------------------------ frames

class Frames:
    """Double-buffered frame slots; the guest reads slot (seq & 1)."""

    def __init__(self):
        self.seq = 0
        self.lock = threading.Lock()

    def put(self, idx, pal6=None):
        """idx: 64000 uint8 palette indices; pal6: (120,3) 6-bit palette or
        None for the fixed RGB332 palette."""
        with self.lock:
            slot = SLOTS[(self.seq + 1) & 1]
            m[slot:slot + FRAME] = idx.tobytes() if hasattr(idx, "tobytes") else idx
            if pal6 is not None:
                m[slot + PAL_IN_SLOT:slot + PAL_IN_SLOT + NCOL * 3] = pal6.astype(np.uint8).tobytes()
            put32(0x18, 0 if pal6 is None else 1)
            self.seq += 1
            put32(0x08, self.seq)


frames = Frames()


def stop_proc(p):
    if not p:
        return
    try:
        p.send_signal(signal.SIGCONT)
        p.terminate()
        p.wait(2)
    except subprocess.TimeoutExpired:
        p.kill()
    except OSError:
        pass


# ------------------------------------------------------------------ camera

VIDIOC_G_CTRL, VIDIOC_S_CTRL = 0xC008561B, 0xC008561C
CID_EXPOSURE_AUTO_PRIORITY = 0x009A0903


def v4l2_ctrl(dev, cid, value=None):
    """Read (and optionally set) a V4L2 control. Best effort."""
    try:
        f = os.open(dev, os.O_RDWR | os.O_NONBLOCK)
    except OSError:
        return None
    try:
        buf = bytearray(struct.pack("<Ii", cid, 0))
        fcntl.ioctl(f, VIDIOC_G_CTRL, buf)
        old = struct.unpack("<Ii", buf)[1]
        if value is not None and value != old:
            fcntl.ioctl(f, VIDIOC_S_CTRL, bytearray(struct.pack("<Ii", cid, value)))
        return old
    except OSError:
        return None
    finally:
        os.close(f)


def camera_name():
    try:
        name = open(f"/sys/class/video4linux/{os.path.basename(device)}/name").read().strip()
        return name.split(":")[0].strip() or "Webcam"
    except OSError:
        return "Webcam"


class Camera:
    def __init__(self):
        self.proc = None
        self.fast = True
        self.prio = None

    def running(self):
        return self.proc is not None

    def start(self):
        if device == "test":
            src = ["-re", "-f", "lavfi", "-i", "testsrc2=size=640x480:rate=30"]
        else:
            if not os.path.exists(device):
                put32(0x10, 2)
                message("No camera found on host")
                return
            # ask for the full 30 fps; in dim light most webcams halve their
            # frame rate for longer exposures unless told not to
            src = ["-f", "v4l2", "-thread_queue_size", "4"]
            if self.fast:
                src += ["-framerate", "30", "-video_size", "640x480"]
                self.prio = v4l2_ctrl(device, CID_EXPOSURE_AUTO_PRIORITY, 0)
            src += ["-i", device]
        cmd = ["ffmpeg", "-loglevel", "error", "-nostdin", "-fflags", "nobuffer", "-flags", "low_delay",
               *src,
               "-vf", "scale=320:200:flags=bicubic:sws_dither=ed,format=rgb8",
               "-f", "rawvideo", "-"]
        p = subprocess.Popen(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE, bufsize=0)
        self.proc = p
        threading.Thread(target=self.pump, args=(p,), daemon=True).start()
        message("Test pattern" if device == "test" else camera_name())

    def pump(self, proc):
        got = False
        t0 = time.monotonic()
        while True:
            buf = read_exact(proc.stdout, FRAME)
            if buf is None:
                break
            img = LUT[np.frombuffer(buf, np.uint8).reshape(H, W)]
            if u32(0x48) & 1:
                img = img[:, ::-1]
            frames.put(np.ascontiguousarray(img))
            if not got:
                put32(0x10, 1)
                got = True
        if self.proc is proc:            # died on its own (busy, unplugged)
            err = proc.stderr.read().decode(errors="replace").strip().splitlines()
            self.proc = None
            if self.fast and not got and time.monotonic() - t0 < 3 and device != "test":
                self.fast = False        # camera refused 640x480@30: try its defaults
                self.restore()
                return
            put32(0x10, 2)
            message("Camera busy" if any("busy" in e.lower() for e in err) else "Camera error")

    def restore(self):
        if self.prio is not None and device != "test":
            v4l2_ctrl(device, CID_EXPOSURE_AUTO_PRIORITY, self.prio)
            self.prio = None

    def stop(self):
        p, self.proc = self.proc, None
        stop_proc(p)
        self.restore()


def read_exact(f, n):
    chunks, got = [], 0
    while got < n:
        b = f.read(n - got)
        if not b:
            return None
        chunks.append(b)
        got += len(b)
    return b"".join(chunks)


# ------------------------------------------------------------------ adaptive palette helpers

def quantize_rgb(rgb, dither=False):
    """(200,320,3) uint8 -> (indices 16..135, 6-bit palette (120,3))."""
    from PIL import Image
    im = Image.fromarray(rgb, "RGB")
    q = im.quantize(colors=NCOL, method=Image.Quantize.MEDIANCUT if dither else Image.Quantize.FASTOCTREE,
                    dither=Image.Dither.FLOYDSTEINBERG if dither else Image.Dither.NONE)
    idx = np.asarray(q, dtype=np.uint8) + BASE
    pal = np.asarray(q.getpalette()[:NCOL * 3], dtype=np.uint16)
    pal = np.pad(pal, (0, NCOL * 3 - len(pal)))
    return idx, (pal * 63 // 255).reshape(NCOL, 3)


# ------------------------------------------------------------------ screen

class Screen:
    """Your real desktop. GNOME/KDE Wayland: xdg-desktop-portal RemoteDesktop
    (screen + pointer) with a restore token so the permission dialog only
    shows once. 'test' mode uses a synthetic 1280x720 desktop."""

    LEVELS = (1, 2, 3, 4, 6)

    def __init__(self):
        self.thread = None
        self.stop_ev = threading.Event()
        self.cmds = queue.Queue()
        self.zoom = 0
        self.cx = self.cy = 0.5
        self.fw = self.fh = 0
        self.view = (0, 0, 1, 1, 0, 0, W, H)     # vx vy vw vh | ox oy dw dh
        self.control = False
        self.buttons = 0

    def running(self):
        return self.thread is not None and self.thread.is_alive()

    def start(self):
        self.stop_ev.clear()
        self.thread = threading.Thread(target=self.run, daemon=True)
        self.thread.start()

    def stop(self):
        self.stop_ev.set()
        if self.thread:
            self.thread.join(3)
        self.thread = None

    # ---- view geometry (frame pixels) ----
    def compute_view(self):
        fw, fh = self.fw, self.fh
        z = self.LEVELS[self.zoom]
        if z == 1:
            vw, vh = fw, fh
            if fw * H >= fh * W:
                dw, dh = W, max(1, fh * W // fw)
            else:
                dw, dh = max(1, fw * H // fh), H
        else:
            vw = max(W, fw // z)
            vh = min(fh, vw * H // W)
            vw = min(fw, vh * W // H)
            dw, dh = W, H
        vx = int(min(max(self.cx * fw - vw / 2, 0), fw - vw))
        vy = int(min(max(self.cy * fh - vh / 2, 0), fh - vh))
        self.cx, self.cy = (vx + vw / 2) / fw, (vy + vh / 2) / fh
        self.view = (vx, vy, vw, vh, (W - dw) // 2, (H - dh) // 2, dw, dh)
        put32(0x118, z)

    def guest_to_frame(self, gx, gy):
        vx, vy, vw, vh, ox, oy, dw, dh = self.view
        fx = vx + (min(max(gx - ox, 0), dw - 1) + 0.5) * vw / dw
        fy = vy + (min(max(gy - oy, 0), dh - 1) + 0.5) * vh / dh
        return fx, fy

    def handle(self, cmd, a1, a2, a3):
        if not self.fw:
            return
        if cmd == 20:                                   # zoom at guest point
            fx, fy = self.guest_to_frame(a1, a2)
            d = a3 - 0x100000000 if a3 & 0x80000000 else a3
            if d == 0:
                self.zoom = 0
            else:
                self.zoom = min(max(self.zoom + d, 0), len(self.LEVELS) - 1)
                self.cx, self.cy = fx / self.fw, fy / self.fh
        elif cmd == 21:                                 # pan (guest pixels)
            vx, vy, vw, vh, ox, oy, dw, dh = self.view
            dx = a1 - 0x100000000 if a1 & 0x80000000 else a1
            dy = a2 - 0x100000000 if a2 & 0x80000000 else a2
            self.cx += dx * vw / dw / self.fw
            self.cy += dy * vh / dh / self.fh
        elif cmd == 22:                                 # mouse: x y buttons
            self.pointer(*self.guest_to_frame(a1, a2), a3)
            return
        self.compute_view()
        self.dirty = True

    # ---- portal ----
    def run(self):
        put32(0x10, 0)
        message("Connecting...")
        try:
            if screen_mode == "test":
                self.run_test()
            else:
                self.run_portal()
        except Exception as e:                          # noqa: BLE001
            log("screen:", repr(e))
            put32(0x10, 2)
            message(str(e)[:31] or "Screen capture failed")
        put32(0x11C, 0)

    def publish(self, rgb_full):
        fh, fw = rgb_full.shape[:2]
        if (fw, fh) != (self.fw, self.fh):
            self.fw, self.fh = fw, fh
            self.compute_view()
        vx, vy, vw, vh, ox, oy, dw, dh = self.view
        from PIL import Image
        crop = Image.fromarray(np.ascontiguousarray(rgb_full[vy:vy + vh, vx:vx + vw]), "RGB")
        small = np.asarray(crop.resize((dw, dh), Image.LANCZOS if vw > dw * 2 else Image.BILINEAR
                                       if vw > dw else Image.NEAREST))
        canvas = np.zeros((H, W, 3), np.uint8)
        canvas[oy:oy + dh, ox:ox + dw] = small
        idx, pal = quantize_rgb(canvas)
        frames.put(idx, pal)
        put32(0x10, 1)

    def loop(self, grab, interval=1 / 20):
        """grab() -> latest full-res RGB frame or None (no change)."""
        last, last_t = None, 0.0
        self.dirty = True
        while not self.stop_ev.is_set():
            while not self.cmds.empty():
                self.handle(*self.cmds.get())
            f = grab()
            if f is not None:
                last = f
                self.dirty = True
            now = time.monotonic()
            if last is not None and self.dirty and now - last_t >= interval:
                self.publish(last)
                self.dirty, last_t = False, now
            elif f is None:
                time.sleep(0.01)

    def run_test(self):
        p = subprocess.Popen(["ffmpeg", "-loglevel", "error", "-nostdin", "-re", "-f", "lavfi", "-i",
                              "testsrc2=size=1280x720:rate=10", "-f", "rawvideo", "-pix_fmt", "rgb24", "-"],
                             stdout=subprocess.PIPE, bufsize=0)
        self.control = True
        put32(0x11C, 1)
        struct.pack_into("<HH", m, 0x124, 1280, 720)
        put_str(0x140, 64, "Test desktop")
        latest = [None]

        def reader():
            while True:
                b = read_exact(p.stdout, 1280 * 720 * 3)
                if b is None:
                    break
                latest[0] = np.frombuffer(b, np.uint8).reshape(720, 1280, 3)

        threading.Thread(target=reader, daemon=True).start()

        def grab():
            f, latest[0] = latest[0], None
            return f

        self.ptr = lambda x, y, b: log(f"screen(test): pointer {x:.0f},{y:.0f} buttons {b}")
        try:
            self.loop(grab)
        finally:
            stop_proc(p)

    def pointer(self, fx, fy, buttons):
        if not self.control:
            return
        self.ptr(fx, fy, buttons)
        put32(0x120, u32(0x120) + 1)

    def run_portal(self):
        import dbus
        from dbus.mainloop.glib import DBusGMainLoop
        import gi
        gi.require_version("Gst", "1.0")
        from gi.repository import GLib, Gst
        Gst.init(None)

        bus = dbus.SessionBus(mainloop=DBusGMainLoop())
        obj = bus.get_object("org.freedesktop.portal.Desktop", "/org/freedesktop/portal/desktop")
        rd = dbus.Interface(obj, "org.freedesktop.portal.RemoteDesktop")
        sc = dbus.Interface(obj, "org.freedesktop.portal.ScreenCast")
        sender = bus.get_unique_name()[1:].replace(".", "_")
        counter = [0]

        def request(method, *args, opts=None):
            counter[0] += 1
            token = f"otherside{os.getpid()}_{counter[0]}"
            path = f"/org/freedesktop/portal/desktop/request/{sender}/{token}"
            res, loop = {}, GLib.MainLoop()

            def on_response(code, results):
                res["code"], res["results"] = int(code), results
                loop.quit()

            match = bus.add_signal_receiver(on_response, "Response", "org.freedesktop.portal.Request",
                                            "org.freedesktop.portal.Desktop", path)
            o = dict(opts or {})
            o["handle_token"] = token
            method(*args, o)

            def tick():
                if self.stop_ev.is_set():
                    res["code"] = 99
                    loop.quit()
                return True

            GLib.timeout_add(200, tick)
            loop.run()
            match.remove()
            if res.get("code") != 0:
                raise RuntimeError("Screen sharing cancelled" if res.get("code") in (1, 99)
                                   else "Screen sharing failed")
            return res["results"]

        os.makedirs(cfg_dir, exist_ok=True)
        tok_file = os.path.join(cfg_dir, "screen-token")
        try:
            token = open(tok_file).read().strip()
        except OSError:
            token = ""
        message("Waiting for permission...")
        session = None
        remote = True
        try:
            r = request(rd.CreateSession, opts={"session_handle_token": f"otherside{os.getpid()}"})
            session = r["session_handle"]
            o = {"types": dbus.UInt32(3), "persist_mode": dbus.UInt32(2)}
            if token:
                o["restore_token"] = token
            request(rd.SelectDevices, session, opts=o)
            request(sc.SelectSources, session, opts={"types": dbus.UInt32(1), "multiple": False,
                                                     "cursor_mode": dbus.UInt32(2)})
            r = request(rd.Start, session, "")
            if int(r.get("devices", 0)) & 2 == 0:
                remote = False
        except dbus.exceptions.DBusException as e:     # no RemoteDesktop: screencast only
            log("screen: remote desktop unavailable:", e.get_dbus_message())
            remote = False
            r = request(sc.CreateSession, opts={"session_handle_token": f"othersidesc{os.getpid()}"})
            session = r["session_handle"]
            o = {"types": dbus.UInt32(1), "multiple": False, "cursor_mode": dbus.UInt32(2),
                 "persist_mode": dbus.UInt32(2)}
            if token:
                o["restore_token"] = token
            request(sc.SelectSources, session, opts=o)
            r = request(sc.Start, session, "")
        if r.get("restore_token"):
            with open(tok_file, "w") as f:
                f.write(str(r["restore_token"]))
        streams = r.get("streams") or []
        if not streams:
            raise RuntimeError("No screen was shared")
        node, props = int(streams[0][0]), streams[0][1]
        lw, lh = (int(v) for v in props.get("size", (0, 0))) if "size" in props else (0, 0)
        pw_fd = sc.OpenPipeWireRemote(session, {}).take()

        pipe = Gst.parse_launch(
            f"pipewiresrc fd={pw_fd} path={node} always-copy=true do-timestamp=true ! "
            "videoconvert ! video/x-raw,format=RGB ! appsink name=sink max-buffers=1 drop=true sync=false")
        sink = pipe.get_by_name("sink")
        pipe.set_state(Gst.State.PLAYING)
        self.control = remote
        put32(0x11C, 1 if remote else 0)
        put_str(0x140, 64, "Your desktop")

        def grab():
            s = sink.emit("try-pull-sample", 30 * Gst.MSECOND)
            if s is None:
                return None
            st = s.get_caps().get_structure(0)
            w, h = st.get_value("width"), st.get_value("height")
            buf = s.get_buffer()
            ok, info = buf.map(Gst.MapFlags.READ)
            if not ok:
                return None
            try:
                stride = len(info.data) // h
                a = np.frombuffer(info.data, np.uint8).reshape(h, stride)[:, :w * 3].reshape(h, w, 3).copy()
            finally:
                buf.unmap(info)
            if not lw:
                struct.pack_into("<HH", m, 0x124, w, h)
            return a

        if lw:
            struct.pack_into("<HH", m, 0x124, lw, lh)

        def ptr(fx, fy, buttons):
            sw, sh = (lw, lh) if lw else (self.fw, self.fh)
            x, y = fx * sw / self.fw, fy * sh / self.fh
            rd.NotifyPointerMotionAbsolute(session, {}, dbus.UInt32(node), float(x), float(y))
            for bit, code in ((1, 0x110), (2, 0x111)):     # BTN_LEFT, BTN_RIGHT
                if (buttons ^ self.buttons) & bit:
                    rd.NotifyPointerButton(session, {}, code, dbus.UInt32(1 if buttons & bit else 0))
            self.buttons = buttons

        self.ptr = ptr
        try:
            self.loop(grab)
        finally:
            pipe.set_state(Gst.State.NULL)
            try:
                os.close(pw_fd)
            except OSError:
                pass
            try:
                bus.get_object("org.freedesktop.portal.Desktop", session).Close(
                    dbus_interface="org.freedesktop.portal.Session")
            except Exception:                           # noqa: BLE001
                pass


# ------------------------------------------------------------------ tube

T_IDLE, T_SEARCHING, T_RESULTS, T_LOADING, T_PLAYING, T_PAUSED, T_ENDED, T_ERROR = range(8)
FPS = 30


def fmt_dur(s):
    if not s:
        return "live"
    s = int(s)
    return f"{s // 3600}:{s // 60 % 60:02d}:{s % 60:02d}" if s >= 3600 else f"{s // 60}:{s % 60:02d}"


class Tube:
    def __init__(self):
        self.results = []
        self.urls = {}
        self.proc = None
        self.cur = None
        self.pos0 = 0.0
        self.nframes = 0
        self.gen = 0
        self.lock = threading.Lock()

    def state(self, s, msg=None):
        put32(0x104, s)
        if msg:
            message(msg)

    def ytdlp(self):
        return shutil.which("yt-dlp") or os.path.expanduser("~/.local/bin/yt-dlp")

    # ---- search ----
    def search(self, q):
        q = q.strip()
        if not q:
            return
        self.kill()
        self.gen += 1
        self.state(T_SEARCHING, "Searching...")
        threading.Thread(target=self._search, args=(q, self.gen), daemon=True).start()

    def _search(self, q, gen):
        entries = None
        for attempt in range(2):                        # YouTube sometimes fails once
            try:
                out = subprocess.run([self.ytdlp(), "--no-update", "-q", "--no-warnings", "--flat-playlist",
                                      "-J", f"ytsearch{NRES}:{q}"], capture_output=True, text=True, timeout=40)
                data = json.loads(out.stdout or "null") or {}
                # unavailable videos come back as null entries: skip them
                entries = [e for e in data.get("entries") or [] if e and e.get("id")][:NRES]
                if entries:
                    break
                log("tube search: no results", (out.stderr or "").strip()[-200:])
            except Exception as e:                      # noqa: BLE001
                log("tube search:", repr(e))
        if gen != self.gen:
            return
        if not entries:
            self.state(T_ERROR, "Search failed (offline?)" if entries is None else "No results")
            return
        self.results = entries
        m[0x200:0x200 + NRES * 128] = bytes(NRES * 128)
        m[OFF_THUMBS:OFF_THUMBS + NRES * TW * TH] = bytes(NRES * TW * TH)
        for i, e in enumerate(entries):
            base = 0x200 + i * 128
            put_str(base, 80, e.get("title") or "?")
            put_str(base + 80, 32, e.get("channel") or e.get("uploader") or "")
            put_str(base + 112, 16, fmt_dur(e.get("duration")))
        put32(0x108, len(entries))
        put32(0x114, u32(0x114) + 1)
        self.state(T_RESULTS)
        threads = [threading.Thread(target=self._thumb, args=(i, e["id"]), daemon=True)
                   for i, e in enumerate(entries)]
        for t in threads:
            t.start()
        for t in threads:
            t.join(10)
        if gen == self.gen:
            put32(0x114, u32(0x114) + 1)                # thumbnails ready: redraw

    def _thumb(self, i, vid):
        from PIL import Image
        import io
        try:
            req = urllib.request.Request(f"https://i.ytimg.com/vi/{vid}/mqdefault.jpg",
                                         headers={"User-Agent": "Mozilla/5.0"})
            data = urllib.request.urlopen(req, timeout=8).read()
            im = Image.open(io.BytesIO(data)).convert("RGB").resize((TW, TH), Image.LANCZOS)
            a = np.asarray(im, dtype=np.uint16)
            r = (a[..., 0] * 7 + 127) // 255
            g = (a[..., 1] * 7 + 127) // 255
            b = (a[..., 2] * 3 + 127) // 255
            idx = (r << 5 | g << 2 | b).astype(np.uint8)
            off = OFF_THUMBS + i * TW * TH
            m[off:off + TW * TH] = idx.tobytes()
        except Exception as e:                          # noqa: BLE001
            log("tube thumb:", repr(e))

    # ---- playback ----
    def play(self, i):
        if not 0 <= i < len(self.results):
            return
        self.kill()
        self.gen += 1
        e = self.results[i]
        self.cur = e
        put_str(0x140, 64, e.get("title") or "")
        put32(0x10C, 0)
        put32(0x110, int(e.get("duration") or 0))
        self.state(T_LOADING, "Loading video...")
        threading.Thread(target=self._play, args=(0.0, self.gen), daemon=True).start()

    def _play(self, pos, gen):
        e = self.cur
        vid = e["id"]
        try:
            if vid not in self.urls:
                out = subprocess.run([self.ytdlp(), "--no-update", "-q", "--no-warnings", "-g", "-f",
                                      "bv*[height<=360][vcodec^=avc1]+ba/bv*[height<=360]+ba/b[height<=360]/bv*+ba/b",
                                      f"https://www.youtube.com/watch?v={vid}"],
                                     capture_output=True, text=True, timeout=60)
                urls = [u for u in out.stdout.split() if u.startswith("http")]
                if not urls:
                    raise RuntimeError(out.stderr.strip().splitlines()[-1] if out.stderr.strip() else "no stream")
                self.urls[vid] = urls
        except Exception as ex:                         # noqa: BLE001
            log("tube play:", repr(ex))
            if gen == self.gen:
                self.state(T_ERROR, "Can't play this video")
            return
        if gen != self.gen:
            return
        urls = self.urls[vid]
        net = ["-reconnect", "1", "-reconnect_streamed", "1", "-reconnect_delay_max", "4"]
        cmd = ["ffmpeg", "-loglevel", "error", "-nostdin"]
        for u in urls:
            cmd += [*net, "-ss", f"{pos:.2f}", "-re", "-i", u]
        vf = (f"[0:v]fps={FPS},scale=320:200:force_original_aspect_ratio=decrease:flags=lanczos,"
              "pad=320:200:(ow-iw)/2:(oh-ih)/2,split[a][b];"
              f"[a]palettegen=max_colors={NCOL}:reserve_transparent=0:stats_mode=single[p];"
              "[b][p]paletteuse=new=1:dither=bayer:bayer_scale=3[v]")
        cmd += ["-filter_complex", vf, "-map", "[v]", "-f", "rawvideo", "-pix_fmt", "pal8", "pipe:1"]
        cmd += ["-map", f"{len(urls) - 1}:a:0?", "-f", "pulse", "-buffer_duration", "120",
                "OtherSide Tube"]
        p = subprocess.Popen(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE, bufsize=0)
        with self.lock:
            if gen != self.gen:
                stop_proc(p)
                return
            self.proc, self.pos0, self.nframes = p, pos, 0
        threading.Thread(target=self._pump, args=(p, gen), daemon=True).start()

    def _pump(self, p, gen):
        size = FRAME + 1024
        while True:
            buf = read_exact(p.stdout, size)
            if buf is None:
                break
            if gen != self.gen:
                continue
            idx = np.frombuffer(buf, np.uint8, FRAME)
            pal = np.frombuffer(buf, np.uint8, 1024, FRAME).reshape(256, 4)[:NCOL, [2, 1, 0]]
            frames.put((idx + BASE).astype(np.uint8), pal.astype(np.uint16) * 63 // 255)
            self.nframes += 1
            if self.nframes == 1:
                self.state(T_PLAYING)
                put32(0x10, 1)
            put32(0x10C, int(self.pos()))
        p.wait()
        if gen == self.gen and self.proc is p:
            self.proc = None
            if self.nframes == 0:
                err = p.stderr.read().decode(errors="replace").strip()
                log("tube ffmpeg:", err[-300:])
                self.state(T_ERROR, "Playback failed")
            else:
                self.state(T_ENDED)

    def pos(self):
        return self.pos0 + self.nframes / FPS

    def toggle_pause(self):
        st = u32(0x104)
        if st == T_PLAYING and self.proc:
            self.proc.send_signal(signal.SIGSTOP)
            self.state(T_PAUSED)
        elif st in (T_PAUSED, T_ENDED) and self.cur:
            self.seek(self.pos() if st == T_PAUSED else 0)

    def seek(self, sec):
        if not self.cur:
            return
        dur = int(self.cur.get("duration") or 0)
        sec = max(0.0, min(float(sec), dur - 1.0 if dur else float(sec)))
        self.kill()
        self.gen += 1
        put32(0x10C, int(sec))
        self.pos0, self.nframes = sec, 0
        self.state(T_LOADING)
        threading.Thread(target=self._play, args=(sec, self.gen), daemon=True).start()

    def kill(self):
        with self.lock:
            p, self.proc = self.proc, None
        stop_proc(p)

    def back(self):
        self.kill()
        self.gen += 1
        self.cur = None
        self.state(T_RESULTS if self.results else T_IDLE)

    def handle(self, cmd, a1, a2, a3, text):
        if cmd == 1:
            self.search(text)
        elif cmd == 2:
            self.play(a1)
        elif cmd == 3:
            self.toggle_pause()
        elif cmd == 4:
            self.seek(a1)
        elif cmd == 5:
            self.seek(self.pos() + (a1 - 0x100000000 if a1 & 0x80000000 else a1))
        elif cmd == 6:
            self.back()


# ------------------------------------------------------------------ saving

# ------------------------------------------------------------------ web browser

WEB_TOP, WEB_W, WEB_H = 25, 316, 175          # where the page goes in the guest frame
WEB_VW, WEB_VH = 395, 219                      # CSS viewport (0.8x -> 316x175)
WEB_HOME = "https://www.bing.com/"
WEB_UA = ("Mozilla/5.0 (Linux; Android 14; Pixel 8) AppleWebKit/537.36 "
          "(KHTML, like Gecko) Chrome/130.0.0.0 Mobile Safari/537.36")
WEB_KEYS = {8: ("Backspace", 8), 9: ("Tab", 9), 13: ("Enter", 13), 27: ("Escape", 27),
            33: ("PageUp", 33), 34: ("PageDown", 34), 35: ("End", 35), 36: ("Home", 36),
            37: ("ArrowLeft", 37), 38: ("ArrowUp", 38), 39: ("ArrowRight", 39),
            40: ("ArrowDown", 40), 46: ("Delete", 46)}


def chromium_bin():
    for b in ("chromium-browser", "chromium", "google-chrome", "google-chrome-stable"):
        if shutil.which(b):
            return shutil.which(b)
    return None


def die_with_parent():
    """preexec_fn: the child gets SIGTERM if the bridge dies (even SIGKILL)."""
    import ctypes
    ctypes.CDLL("libc.so.6", use_errno=True).prctl(1, signal.SIGTERM)     # PR_SET_PDEATHSIG


def free_profile(prof):
    """Kill a Chromium left over from a crashed bridge that still holds the
    profile (its SingletonLock points at "host-pid")."""
    try:
        pid = int(os.readlink(os.path.join(prof, "SingletonLock")).rsplit("-", 1)[1])
        os.kill(pid, signal.SIGTERM)
        for _ in range(30):
            os.kill(pid, 0)
            time.sleep(0.1)
    except (OSError, ValueError, IndexError):
        pass
    for f in ("SingletonLock", "SingletonSocket", "SingletonCookie"):
        try:
            os.remove(os.path.join(prof, f))
        except OSError:
            pass


class CDP:
    """Minimal Chrome DevTools Protocol client (one page target)."""

    def __init__(self, ws_url, on_event):
        from websockets.sync.client import connect
        self.ws = connect(ws_url, max_size=None, open_timeout=10)
        self.on_event = on_event
        self.next_id = 0
        self.waiting = {}
        self.lock = threading.Lock()
        threading.Thread(target=self.reader, daemon=True).start()

    def reader(self):
        try:
            for raw in self.ws:
                msg = json.loads(raw)
                if "id" in msg:
                    ev = self.waiting.pop(msg["id"], None)
                    if ev:
                        ev[1] = msg
                        ev[0].set()
                else:
                    try:
                        self.on_event(msg.get("method"), msg.get("params", {}))
                    except Exception as e:      # noqa: BLE001
                        log("web event:", repr(e))
        except Exception:                       # noqa: BLE001
            pass
        for ev in list(self.waiting.values()):
            ev[0].set()

    def send(self, method, params=None, wait=True, timeout=10):
        with self.lock:
            self.next_id += 1
            i = self.next_id
            ev = [threading.Event(), None]
            if wait:
                self.waiting[i] = ev
            self.ws.send(json.dumps({"id": i, "method": method, "params": params or {}}))
        if not wait:
            return None
        ev[0].wait(timeout)
        res = ev[1] or {}
        return res.get("result", {})

    def close(self):
        try:
            self.ws.close()
        except Exception:                       # noqa: BLE001
            pass


class Web:
    """A real Chromium (headless) rendered into the 16-bit guest: the page is
    streamed with Page.startScreencast (so video plays), the guest's clicks,
    keys and scrolling are injected with Input.*; sound plays on the host."""

    def __init__(self):
        self.thread = None
        self.stop_ev = threading.Event()
        self.cmds = queue.Queue()
        self.proc = None
        self.cdp = None
        self.buttons = 0
        self.mx = self.my = 0

    def running(self):
        return self.thread is not None and self.thread.is_alive()

    def start(self):
        self.stop_ev.clear()
        self.thread = threading.Thread(target=self.run, daemon=True)
        self.thread.start()

    def stop(self):
        self.stop_ev.set()
        if self.thread:
            self.thread.join(5)
        self.thread = None

    # ---- chromium ----
    def launch(self):
        exe = chromium_bin()
        if not exe:
            raise RuntimeError("Chromium not installed")
        prof = os.path.join(cfg_dir, "browser")
        os.makedirs(prof, exist_ok=True)
        free_profile(prof)
        port_file = os.path.join(prof, "DevToolsActivePort")
        if os.path.exists(port_file):
            os.remove(port_file)
        self.proc = subprocess.Popen(
            [exe, "--headless=new", "--remote-debugging-port=0", f"--user-data-dir={prof}",
             f"--window-size={WEB_VW},{WEB_VH}", f"--user-agent={WEB_UA}",
             "--autoplay-policy=no-user-gesture-required", "--no-first-run",
             "--no-default-browser-check", "--hide-scrollbars",
             "--disable-blink-features=AutomationControlled", WEB_HOME],
            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, start_new_session=True,
            preexec_fn=die_with_parent)
        for _ in range(150):
            if os.path.exists(port_file):
                lines = open(port_file).read().split()
                if len(lines) >= 1 and lines[0].isdigit():
                    port = int(lines[0])
                    break
            if self.proc.poll() is not None or self.stop_ev.is_set():
                raise RuntimeError("Chromium did not start")
            time.sleep(0.1)
        else:
            raise RuntimeError("Chromium did not start")
        for _ in range(50):
            try:
                with urllib.request.urlopen(f"http://127.0.0.1:{port}/json/list", timeout=2) as r:
                    pages = [t for t in json.load(r) if t.get("type") == "page"]
                if pages:
                    return pages[0]["webSocketDebuggerUrl"]
            except Exception:                   # noqa: BLE001
                pass
            time.sleep(0.1)
        raise RuntimeError("No browser page")

    def on_event(self, method, p):
        if method == "Page.screencastFrame":
            self.cdp.send("Page.screencastFrameAck", {"sessionId": p["sessionId"]}, wait=False)
            self.latest = p["data"]
        elif method == "Page.frameStartedLoading":
            self.loading = True
        elif method in ("Page.frameStoppedLoading", "Page.loadEventFired"):
            self.loading = False
        elif method in ("Page.frameNavigated", "Page.navigatedWithinDocument"):
            self.refresh = 0.0

    def publish(self, b64):
        import base64
        import io
        from PIL import Image
        im = Image.open(io.BytesIO(base64.b64decode(b64))).convert("RGB")
        im = im.resize((WEB_W, WEB_H), Image.LANCZOS)
        canvas = np.zeros((H, W, 3), np.uint8)
        canvas[WEB_TOP:WEB_TOP + WEB_H, 0:WEB_W] = np.asarray(im)
        idx, pal = quantize_rgb(canvas)
        frames.put(idx, pal)
        put32(0x10, 1)

    def status(self):
        """URL, title, history and scroll position for the guest's toolbar."""
        r = self.cdp.send("Runtime.evaluate", {"returnByValue": True, "expression":
            "JSON.stringify([location.href, document.title, scrollY,"
            " Math.max(document.documentElement.scrollHeight, document.body ? document.body.scrollHeight : 0),"
            " innerHeight])"}, timeout=3)
        try:
            url, title, sy, sh, ih = json.loads(r["result"]["value"])
        except Exception:                       # noqa: BLE001
            return
        h = self.cdp.send("Page.getNavigationHistory", timeout=3)
        i, n = h.get("currentIndex", 0), len(h.get("entries", []))
        flags = (1 if self.loading else 0) | (2 if i > 0 else 0) | (4 if i < n - 1 else 0)
        put32(0x128, flags)
        if sh > ih > 0:
            put32(0x130, int(min(1000, sy * 1000 / sh)))
            put32(0x134, int(max(40, ih * 1000 / sh)))
        else:
            put32(0x130, 0)
            put32(0x134, 1000)
        if url != self.url or title != self.title:
            self.url, self.title = url, title
            put_str(0x140, 64, title or url)
            put_str(0x200, 128, url)
            put32(0x12C, u32(0x12C) + 1)

    def navigate(self, text):
        t = text.strip()
        if not t:
            return
        if "://" in t or t.startswith("about:"):
            url = t
        elif " " not in t and "." in t:
            url = "https://" + t
        else:
            url = "https://www.bing.com/search?q=" + urllib.parse.quote_plus(t)
        self.loading = True
        self.cdp.send("Page.navigate", {"url": url}, wait=False)

    def history(self, step):
        h = self.cdp.send("Page.getNavigationHistory", timeout=3)
        i = h.get("currentIndex", 0) + step
        e = h.get("entries", [])
        if 0 <= i < len(e):
            self.cdp.send("Page.navigateToHistoryEntry", {"entryId": e[i]["id"]}, wait=False)

    def to_css(self, gx, gy):
        return (min(max(gx, 0), WEB_W - 1) * WEB_VW / WEB_W,
                min(max(gy - WEB_TOP, 0), WEB_H - 1) * WEB_VH / WEB_H)

    def handle(self, cmd, a1, a2, a3, text):
        c = self.cdp
        s32 = lambda v: v - 0x100000000 if v & 0x80000000 else v     # noqa: E731
        if cmd == 30:
            self.navigate(text)
        elif cmd == 31:                                 # mouse x y buttons
            x, y = self.to_css(a1, a2)
            c.send("Input.dispatchMouseEvent", {"type": "mouseMoved", "x": x, "y": y,
                                                 "buttons": self.buttons}, wait=False)
            for bit, name in ((1, "left"), (2, "right")):
                if (a3 ^ self.buttons) & bit:
                    down = bool(a3 & bit)
                    self.buttons ^= bit
                    c.send("Input.dispatchMouseEvent", {"type": "mousePressed" if down else "mouseReleased",
                                                         "x": x, "y": y, "button": name, "clickCount": 1,
                                                         "buttons": self.buttons}, wait=False)
            self.mx, self.my = x, y
        elif cmd == 32:                                 # scroll (CSS px)
            c.send("Input.dispatchMouseEvent", {"type": "mouseWheel", "x": WEB_VW / 2, "y": WEB_VH / 2,
                                                 "deltaX": 0, "deltaY": s32(a1)}, wait=False)
        elif cmd == 33:                                 # typed text
            c.send("Input.insertText", {"text": text}, wait=False)
        elif cmd == 34 and a1 in WEB_KEYS:              # special key
            key, vk = WEB_KEYS[a1]
            ev = {"key": key, "code": key, "windowsVirtualKeyCode": vk, "nativeVirtualKeyCode": vk}
            down = dict(ev, type="keyDown")
            if a1 == 13:
                down["text"] = "\r"
            c.send("Input.dispatchKeyEvent", down, wait=False)
            c.send("Input.dispatchKeyEvent", dict(ev, type="keyUp"), wait=False)
        elif cmd == 35:
            self.history(-1)
        elif cmd == 36:
            self.history(1)
        elif cmd == 37:
            self.loading = True
            c.send("Page.reload", wait=False)
        elif cmd == 38:
            self.navigate(WEB_HOME)
        elif cmd == 39:
            c.send("Page.stopLoading", wait=False)
        self.refresh = 0.0

    def run(self):
        put32(0x10, 0)
        put32(0x128, 0)
        message("Starting Chromium...")
        self.url = self.title = None
        self.latest, self.loading, self.refresh = None, False, 0.0
        try:
            ws = self.launch()
            self.cdp = CDP(ws, self.on_event)
            c = self.cdp
            c.send("Page.enable")
            c.send("Runtime.enable")
            c.send("Emulation.setDeviceMetricsOverride", {"width": WEB_VW, "height": WEB_VH,
                                                          "deviceScaleFactor": 1, "mobile": True})
            c.send("Emulation.setTouchEmulationEnabled", {"enabled": False})
            c.send("Page.startScreencast", {"format": "jpeg", "quality": 80, "maxWidth": WEB_VW,
                                            "maxHeight": WEB_VH, "everyNthFrame": 1})
            self.loading = True
            message("Loading...")
            while not self.stop_ev.is_set():
                if self.proc.poll() is not None:
                    raise RuntimeError("Chromium exited")
                while not self.cmds.empty():
                    self.handle(*self.cmds.get())
                f, self.latest = self.latest, None
                if f:
                    self.publish(f)
                now = time.monotonic()
                if now >= self.refresh:
                    self.status()
                    self.refresh = now + 0.4
                if not f:
                    time.sleep(0.01)
        except Exception as e:                          # noqa: BLE001
            log("web:", repr(e))
            put32(0x10, 2)
            message(str(e)[:31] or "Browser failed")
        finally:
            if self.cdp:
                try:
                    self.cdp.send("Browser.close", wait=False)
                except Exception:                       # noqa: BLE001
                    pass
                self.cdp.close()
                self.cdp = None
            if self.proc:
                try:
                    self.proc.wait(3)
                except subprocess.TimeoutExpired:
                    os.killpg(self.proc.pid, signal.SIGKILL)
                self.proc = None
            put32(0x128, 0)


def save_picture():
    kind = u32(0x4C)
    idx = np.frombuffer(m[OFF_SAVE:OFF_SAVE + FRAME], np.uint8)
    pal = np.frombuffer(m[OFF_SAVE_PAL:OFF_SAVE_PAL + 768], np.uint8).reshape(256, 3)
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
    put_str(0x60, 32, name)
    print(f"hostlink: saved {path}", flush=True)


# ------------------------------------------------------------------ main loop

def main():
    cam, scr, tube, web = Camera(), Screen(), Tube(), Web()
    last_want, want_seen, beat = u32(0x40), 0.0, 0
    prev_src = -1
    retry_at = 0.0
    done = u32(0x44)
    put32(0x50, done)
    cmd_done = u32(0x84)
    put32(0x100, cmd_done)
    if not shutil.which("ffmpeg"):
        log("ffmpeg not found, video disabled")
    while True:
        now = time.monotonic()
        beat += 1
        put32(0x14, beat)

        w = u32(0x40)
        if w != last_want:
            last_want, want_seen = w, now
        active = now - want_seen < 1.5
        src = u32(0x80) if active else -1
        if src != prev_src:
            put32(0x10, 0)                              # no stale frames for the new app
            prev_src = src

        if src == SRC_CAMERA:
            if not cam.running() and now >= retry_at:
                cam.start()
                retry_at = now + 3
        elif cam.running():
            cam.stop()
        if src == SRC_SCREEN:
            if not scr.running() and now >= retry_at:
                scr.start()
                retry_at = now + 5
        elif scr.running():
            scr.stop()
        if src == SRC_WEB:
            if not web.running() and now >= retry_at:
                web.start()
                retry_at = now + 5
        elif web.running():
            web.stop()
        if src != SRC_TUBE and tube.proc:
            tube.back()
        if src == -1:
            put32(0x10, 0)

        seq = u32(0x84)
        if seq != cmd_done:
            c, a1, a2, a3 = struct.unpack_from("<IIII", m, 0x88)
            text = bytes(m[0xB0:0xE0]).split(b"\0")[0].decode("ascii", "replace")
            try:
                if c >= 30:
                    web.cmds.put((c, a1, a2, a3, text))
                elif c >= 20:
                    scr.cmds.put((c, a1, a2, a3))
                else:
                    tube.handle(c, a1, a2, a3, text)
            except Exception as e:                      # noqa: BLE001
                log("command failed:", repr(e))
            cmd_done = seq
            put32(0x100, cmd_done)

        req = u32(0x44)
        if req != done:
            try:
                save_picture()
            except Exception as e:  # never kill the bridge over a bad save
                log("save failed:", repr(e))
            done = req
            put32(0x50, done)
        time.sleep(0.01)


try:
    main()
except KeyboardInterrupt:
    pass

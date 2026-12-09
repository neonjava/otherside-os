# OtherSide OS (GMU Mike OS)

[![Build and test](https://github.com/neonjava/gmu-mike-os/actions/workflows/ci.yml/badge.svg)](https://github.com/neonjava/gmu-mike-os/actions/workflows/ci.yml)

A 16-bit real-mode operating system built on **MikeOS 4.7 / GMU OS 0.1** for the
*UE25CS2304 Operating System* project-based-learning course, then pushed far past it:
a graphical desktop, a file explorer, games, a paint program — and a real **web browser**,
**webcam**, **YouTube** and a live view of your **PC screen**, all running inside a BIOS-era OS.
It boots from a USB stick too, even on modern UEFI-only laptops.

![Desktop](docs/screenshots/desktop.png)

| YouTube in 16-bit | Your real desktop (test feed) | Real webcam, 30 fps |
|---|---|---|
| ![YouTube](docs/screenshots/playing.png) | ![PC Screen](docs/screenshots/screen.png) | ![Camera](docs/screenshots/camera.png) |

A real web browser (Chromium streamed into the 16-bit OS — pages, search, scrolling, video):

| Search | Wikipedia | YouTube in the browser |
|---|---|---|
| ![Search](docs/screenshots/browser-search.png) | ![Wikipedia](docs/screenshots/browser-wiki.png) | ![YouTube](docs/screenshots/browser-yt.png) |

Camera filters, live from a real webcam inside the 16-bit OS:

| Thermal | Sepia | Pop art |
|---|---|---|
| ![Thermal](docs/screenshots/camera-thermal.png) | ![Sepia](docs/screenshots/camera-sepia.png) | ![Pop art](docs/screenshots/camera-pop.png) |

## Quick start

Requirements (Linux): `qemu-system-i386`. For building: `nasm`, `gcc`, `binutils`, `mtools`.
For the camera / YouTube / PC Screen / Browser apps: `python3` with `numpy`, `pillow` and
`websockets`, `ffmpeg`, `yt-dlp` (YouTube) and `chromium` (Browser).

```sh
./run-otherside.sh             # boot the prebuilt image in a QEMU window
./build-otherside.sh           # rebuild kernel + all C apps into the floppy images
```

| Option | Effect |
|---|---|
| `./run-otherside.sh -f` | start full screen (Ctrl+Alt+F toggles) |
| `--no-camera` | don't start the host bridge |
| `CAMERA=/dev/video2` | use another webcam |
| `CAMERA=test` / `SCREEN=test` | moving test pattern / fake desktop instead of real devices |

Prebuilt floppy images are in `disk_images/` and attached to every
[release](https://github.com/neonjava/gmu-mike-os/releases).

### Boot it from a USB stick

```sh
./make-usb.sh                  # -> disk_images/otherside-usb.img (33 MB)
sudo dd if=disk_images/otherside-usb.img of=/dev/sdX bs=1M conv=fsync
```

The stick boots on old BIOS PCs directly, and on UEFI-only PCs through
[ReBIOS](https://github.com/ReBIOS-Project/ReBIOS) (SeaBIOS + an emulated VGA under VT-x),
which `make-usb.sh` puts in a small EFI partition. Turn off Secure Boot and keep VT-x and VT-d
on. The kernel tells programs which drive it booted from (service `0x00D5`), so the file
explorer and media apps work from the stick. The webcam / YouTube / Screen / Browser apps need
the QEMU host link and say so on real hardware.

## What's inside

**Desktop (DESKTOP.BIN)** – 320×200 VGA desktop with icons, start menu, taskbar clock,
draggable windows (Calculator, Clock, Settings, About, Power), absolute mouse that just
follows your pointer, and a **file explorer** (open / view / delete / info).

| App | Features |
|---|---|
| **Browser** | real Chromium: address bar, search, back / forward / reload / home, links, forms, scrolling, live video |
| **YouTube** | search with thumbnails, 30 fps playback, pause, seek, progress bar |
| **Screen** | your real desktop live, zoom up to 6×, optional click-through control |
| **Camera** | real webcam at 30 fps, 8 filters, mirror, self-timer, gallery, save PNG to PC |
| **Paint** | pencil, brush, spray, line, rectangle, box, circle, fill, eraser, picker, undo, save to PC |
| **Games** | Mines, Blocks, Bricks, Tic-Tac-Toe (unbeatable minimax), Game of Life |
| **Tools** | System Monitor, Piano, Fractal explorer, Stopwatch/Timer, Visuals, Hex Viewer |
| **Video / Sound** | OtherFlix video player, VLC-style audio player (Sound Blaster 16) |
| **Snake**, **Debian** | Snake in C; boot a Debian + Firefox VM for full YouTube |

**CLI** (`OTHERSIDE>` prompt): `DIR`, `LS`, `CAT`, `COPY`, `REN`, `DEL`, `SIZE`, `TIME`,
`DATE`, `VER`, `ABOUT`, `MOTD`, `BEEP`, `FAAH`, `VIDEO`, `SNAKE`, `BOOTDEBIAN`, `HELP`.

## How a 16-bit OS plays YouTube and browses the web

A real-mode OS has no USB, network or video-codec drivers, so the heavy lifting happens on
the host and the OS talks to it through shared memory:

```
 webcam / screen / YouTube                          OtherSide OS (16-bit, real mode)
          |                                                   |
  hostlink/hostlink.py  --(256 KB file)-->  QEMU ivshmem PCI device (BAR2)
  ffmpeg, yt-dlp, PipeWire                   found by scanning PCI config space,
  -> 320x200, 120 colours/frame              copied with BIOS int 15h AH=87h
                                             into the VGA back buffer, 30 fps
```

* Frames are **double-buffered** (the host writes one slot while the guest reads the other).
* Each video frame gets its own **adaptive 120-colour palette**; the guest alternates between
  palette indices 16–135 and 136–255 so a new palette never disturbs the frame on screen.
* Commands (search, play, seek, zoom, click, URL, typed keys) go back through a small command block.
* The Browser runs a headless Chromium on the host in a phone-sized layout and streams it with the
  DevTools screencast; clicks, keys and scrolling are injected with `Input.*` events.
* A source only runs while its app is open — the webcam light is off otherwise.

Details are in the comments at the top of [`hostlink/hostlink.py`](hostlink/hostlink.py) and
[`c_src/include/gui16.h`](c_src/include/gui16.h).

## Project history

Every milestone is its own commit (`git log --reverse`). Dates come from the backup files
made during the work.

| Week / version | Change | Main files |
|---|---|---|
| Week 1 | Boot screen rebranded to *OtherSide OS* | `source/kernel.asm` |
| Weeks 2–3 | `OTHERSIDE>` prompt, formatted HELP screen | `source/features/cli.asm` |
| Week 4 | `ABOUT` and `MOTD` commands | `source/features/cli.asm` |
| Week 5 | First C apps: OTHRSIDE, ODDEVEN | `c_src/examples/` |
| Week 6 | GMUINFO runtime system information | `gmuinfo.c`, `gmuos.h` |
| Week 7 | DIR with header and file count | `cli.asm` |
| Week 8 | C wrapper for kernel service 0x0042 (file list) | `gmuos.h`, `fileapi.c` |
| Week 9 | KERNEL.BIN protected from deletion | `disk.asm`, `cli.asm` |
| Week 10 | DASH dashboard app | `dash.c` |
| Oct | FAAH / BEEP sound (PC speaker, Sound Blaster 16), VIDEO, Snake | `cli.asm`, `snake.c` |
| Nov | Debian browser VM, `BOOTDEBIAN` | `browser_vm/` |
| 5.0 | Graphical desktop | `desktop.c` |
| 5.1 | File explorer, vmmouse, windowed zoom | `desktop.c` |
| 5.1+ | Media players | `media.c` |
| 5.2 | Webcam, Paint, Games, Tools, host bridge | `camera.c`, `hostlink/` |
| 5.3 | YouTube, PC Screen, 30 fps camera, CI | `tube.c`, `screen.c` |
| USB | Bootable USB stick (BIOS and UEFI via ReBIOS) | `make-usb.sh`, `bootload.asm` |
| 5.4 | Web browser (Chromium streamed into the OS) | `browser.c`, `hostlink.py` |

## Repository layout

```
source/              kernel and CLI (NASM, 16-bit)
c_src/examples/      C applications (gcc -m16), one .BIN each
c_src/include/       gmuos.h (kernel API), gui16.h (graphics/mouse/FAT12/host link)
hostlink/            host bridge: webcam, screen capture, YouTube, browser, saving PNGs
programs/            files copied onto the floppy (apps, sounds, video frames)
disk_images/         bootable floppy images
browser_vm/          optional Debian + Firefox VM (images not committed)
ci/                  memory-limit check and headless QEMU boot test
gmu_docs/, doc/      course notes and original MikeOS handbooks
upstream_original/   untouched MikeOS kernel and image
```

## CI/CD

GitHub Actions ([`.github/workflows/ci.yml`](.github/workflows/ci.yml)) on every push:

1. builds the kernel, every C app and the floppy images from source;
2. checks that no app grows into its stack (`ci/check_memory.sh`);
3. boots the OS headless in QEMU and verifies that the desktop appears and that live video
   from the host bridge reaches the Camera app (`ci/smoke_test.py`);
4. uploads the disk images and screenshots as build artifacts.

Pushing a tag `v*` also publishes a GitHub release with the bootable images.

## Credits and license

Based on [MikeOS](http://mikeos.sourceforge.net/) 4.7.0 by Mike Saunders and contributors,
via the GMU OS 0.1 teaching edition. The original BSD-style license is in
[`doc/LICENSE.TXT`](doc/LICENSE.TXT) and applies to this project. *Big Buck Bunny*
(screenshot) © Blender Foundation, CC BY 3.0.

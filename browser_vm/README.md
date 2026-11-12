# YouTube in the GMU OS QEMU session

`prepare.sh` creates a separate browser disk from an official Debian cloud
image and a copy of the GMU OS floppy (`gmu-browser.flp`). The GMU OS
kernel has a built-in `BOOTDEBIAN` command that chain-loads that disk.

Run:

```sh
./browser_vm/prepare.sh
./browser_vm/run.sh
```

Boot GMU OS as usual. Open its command line and type `BOOTDEBIAN`. The command
reads the browser disk's boot sector and transfers control to it. The first
browser boot installs Xfce, Firefox ESR, codecs, and sound support through
cloud-init, then reboots into the desktop. YouTube opens automatically.

Later runs retain the browser profile and installed packages in
`browser_vm/browser.qcow2`. The VM uses QEMU user networking and 4 GB RAM.
Shut down the browser system to stop QEMU; rebooting it returns to the GMU OS
floppy because that is the VM's first boot device.

This keeps the existing 16-bit GMU OS as the starting environment. Full
YouTube playback takes place in the Linux browser system after handoff.

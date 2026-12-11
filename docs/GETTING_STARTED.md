# Getting Started

LazarusOS is a classic-Mac-style operating system for x86_64 UEFI machines. The quickest way to see it is in QEMU.

## 1. Install the tools

Debian or Ubuntu:

```bash
sudo apt-get install build-essential gcc-mingw-w64-x86-64 mtools dosfstools \
    qemu-system-x86 ovmf perl
```

The kernel is built with the host GCC (C23), the EFI loader with `x86_64-w64-mingw32-gcc`, and the disk image with `mtools`, `dosfstools` and the Perl scripts in `scripts/`. On other distributions install the equivalent packages; `make check-tools` verifies what is found.

## 2. Build and run

```bash
git clone https://github.com/kramlat/LazarusOS.git
cd LazarusOS
make -j8 build/disk.img   # the bootable UEFI disk image
make qemu                 # build it and boot it in QEMU with OVMF
```

`make qemu` keeps its UEFI variable store in `build/OVMF_VARS.fd`. That file holds PRAM: the saved resolution, sound volume and alert sound. **`make clean` deletes it**, so a clean build starts with defaults.

Extra QEMU arguments go in `QEMU_FLAGS`, for example `make qemu QEMU_FLAGS="-display gtk,grab-on-hover=on"`.

### Resources

Some artwork and extracted resources are not in the repository (part of `resources/` is gitignored). A fresh clone may not build every part until those are in place; the scripts under `scripts/` generate the rest (icons, patterns, sounds, resource files).

### What a good boot looks like

The kernel logs to the serial console, which `make qemu` sends to your terminal. Six `USER: fault` lines are intentional ring-3 self-tests. The boot ends at the desktop with a menu bar, the volume and Trash icons, and the root folder window.

## 3. Look around

- The Apple menu lists the contents of `System Folder:Apple Menu Items`: Control Panels, Jigsaw Puzzle, MacPaint, Scrapbook, SimpleText.
- Control Panels includes Monitors & Sound, where the resolution can be changed live.
- Type the start of a file's name in a folder window to select it; Command-O opens it.
- Dragging a document onto an application's icon opens it in that application.

## Build variants

```bash
make LOCALE_FR=1                 # add French
make LOCALE_DE=1 LOCALE_JA=1     # several languages
make check-exports               # validate the exported symbol surface
make lint                        # the checks the compiler can't do
make info                        # build statistics
```

Every build runs under the strict gate described in [CLAUDE.md](../CLAUDE.md): do not bypass it with `WERROR=`.

## Real hardware

The image can be written to a USB stick and booted on an x86_64 UEFI machine. **Turn Secure Boot off.** Coverage is thin: one confirmed machine so far, so reports of what works and what doesn't are welcome. Keyboards and mice work through PS/2 (often emulated by firmware) and USB through xHCI; EHCI, UHCI and OHCI drivers are still to come.

## Where things are

```
efi/        the UEFI loader
include/    public headers, by subsystem
src/        the kernel and Toolbox, by subsystem (src/Apps/ holds the applications)
tests/      user-mode code (the ring-3 Finder is tests/user/userhello.c) and test programs
scripts/    build-time generators and tools (mostly Perl)
resources/  artwork, strings and device trees
docs/       documentation; docs/archive holds the older planning papers
```

## Troubleshooting

- **Build fails on a warning.** The gate is strict on purpose. Fix the cause; do not add `-Wno-*`.
- **QEMU shows no window.** Check that OVMF is installed and the Makefile's `OVMF_CODE` and `OVMF_VARS` point at it.
- **The mouse drifts away from the host pointer.** Use `grab-on-hover=on`, or an absolute pointer: `-device qemu-xhci -device usb-tablet` works with the xHCI driver.
- **The serial log is empty.** `make qemu` attaches it to your terminal; with your own QEMU command add `-serial stdio`.
- **Resolution is back to default.** `make clean` removed `build/OVMF_VARS.fd`.

More: [Contributing](CONTRIBUTING.md), [Documentation Index](INDEX.md).

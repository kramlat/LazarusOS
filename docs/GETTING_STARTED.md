# Getting Started

LazarusOS is a classic-Mac-style operating system for x86_64 UEFI machines. The quickest way to see it is in QEMU.

## 1. Install the tools

Debian or Ubuntu:

```bash
sudo apt-get install build-essential cmake ninja-build gcc-mingw-w64-x86-64 mtools dosfstools \
    imagemagick perl python3 glslc qemu-system-x86 ovmf
```

The kernel is built with the host GCC (C23), the EFI loader with `x86_64-w64-mingw32-gcc`, and the disk image with `mtools`, `dosfstools` and the Perl scripts in `scripts/`. ImageMagick makes the startup picture. `glslc` (shaderc) compiles QuickDraw's Vulkan shaders (`src/QuickDraw/shaders`) to SPIR-V. On other distributions install the equivalent packages; CMake stops at configure time and names whatever it cannot find.

## 2. Build and run

```bash
git clone https://github.com/kramlat/LazarusOS.git
cd LazarusOS
cmake --preset default                         # configure into build/default
cmake --build --preset default                 # the bootable UEFI disk image: build/default/disk.img
cmake --build --preset default --target qemu   # boot it in QEMU with OVMF
```

The presets are `default` (-O1 with debug symbols), `debug` (-O0, all smoke tests), `release` (-O2, no debug symbols) and `segloader-test`. Options are CMake cache variables, for example `cmake --preset default -DLAZARUS_LOCALES="fr;de;ja"`; `cmake -L` lists them.

The `qemu` target keeps its UEFI variable store in `build/<preset>/OVMF_VARS.fd`. That file holds PRAM: the saved resolution, sound volume and alert sound. A normal rebuild or the `clean` target leave it alone; **deleting the build directory resets it**. Extra QEMU arguments go in `LAZARUS_QEMU_FLAGS`, for example `-DLAZARUS_QEMU_FLAGS="-display;gtk,grab-on-hover=on"`.

### Resources

Everything a build needs is in the repository. Each bundled application keeps its icons and bundle resources next to its source, in `src/Apps/<Name>/resources/`; if one is missing the application builds with an empty resource fork and shows no icon.

### What a good boot looks like

The kernel logs to the serial console, which the `qemu` target sends to your terminal. Six `USER: expected fail` lines are the ring-3 self-tests, which are meant to fail (a real fault logs `USER: fault`). The boot ends at the desktop with a menu bar, the volume and Trash icons, and the root folder window.

## 3. Look around

- The Apple menu lists the contents of `System Folder:Apple Menu Items`: Control Panels, Jigsaw Puzzle, MacPaint, Scrapbook, SimpleText.
- Control Panels includes Monitors & Sound, where the resolution can be changed live.
- Type the start of a file's name in a folder window to select it; Command-O opens it.
- Dragging a document onto an application's icon opens it in that application.

## Other targets

```bash
cmake --build --preset default --target lint           # the checks the compiler can't do
cmake --build --preset default --target lint-strict    # the same, failing on any finding
cmake --build --preset default --target check-exports  # validate the exported symbol surface
cmake --build --preset default --target test-stdlib    # the C library routines against the host libc
```

Every build runs under the strict gate described in [CLAUDE.md](../CLAUDE.md); there is no switch to turn the warnings off.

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
- **QEMU shows no window.** Check that OVMF is installed and that `LAZARUS_OVMF_CODE` and `LAZARUS_OVMF_VARS` point at it (the defaults are the Arch paths; Debian and Ubuntu use `/usr/share/OVMF/OVMF_CODE_4M.fd` and `OVMF_VARS_4M.fd`).
- **The mouse drifts away from the host pointer.** Use `grab-on-hover=on`, or an absolute pointer: `-device qemu-xhci -device usb-tablet` works with the xHCI driver.
- **The serial log is empty.** The `qemu` target attaches it to your terminal; with your own QEMU command add `-serial stdio`.
- **Resolution is back to default.** The build directory (with its `OVMF_VARS.fd`) was deleted.

More: [Contributing](CONTRIBUTING.md), [Documentation Index](INDEX.md).

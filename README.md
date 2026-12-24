# LazarusOS

A continuation of the classic Macintosh operating system for modern 64-bit PCs. LazarusOS boots on x86_64 UEFI machines, draws a System 7-style desktop with a Toolbox written from scratch, and runs its own Finder and applications as ring-3 processes.

It started as a System 7 reimplementation (see [Project Evolution](docs/PROJECT_EVOLUTION.md) for that history, including the project's appearance on Action Retro, and [Featured In](docs/FEATURED_IN.md)). It is now a different thing: the classic Mac OS design, carried forward with a modern kernel underneath.

> **Status: experimental.** It boots to a working desktop in QEMU and on at least one real machine, but hardware coverage is thin and many subsystems are partial. Treat it as a project to read, learn from and help build, not as something to rely on.

## What it is

- **Boots through its own UEFI loader** (`efi/`): reads the kernel and the Toolbox ROM from the disk image, and hands over to a higher-half x86_64 kernel. **Secure Boot must be off**, since the loader is unsigned.
- **A Toolbox in C**: QuickDraw, Window, Menu, Control, Dialog, TextEdit, List, Resource, Scrap, File and Memory Managers, Code Fragment Manager (PEF), Process Manager, Sound Manager, and more under `src/`.
- **Ring-3 userland.** The Finder and the applications run in user mode and call the Toolbox through a bridge (`src/Platform/x86_64/toolbox_bridge.c`, `include/Platform/UserToolbox.h`).
- **HFS+ boot volume**, with HFS code underneath, in a UEFI disk image built by CMake (`build/default/disk.img`).
- **Display** through virtio-gpu with live resolution changes (1440p, 16:10, 4K, 5K and 8K modes), and a second monitor. The chosen resolution is kept in PRAM, emulated in EFI variables.
- **Input**: PS/2 keyboard and mouse, and USB HID through xHCI (including an absolute-pointer tablet). EHCI and UHCI are stubs, OHCI is absent; see the roadmap.
- **Applications**, in `src/Apps/`: SimpleText, MacPaint, Scrapbook and Jigsaw Puzzle (the Apple-menu successor to the slide-puzzle desk accessory). Control panels include Appearance, Date & Time, Keyboard, Labels, and Monitors & Sound.
- **Localization**: resource-based strings, English built in, 37 more languages selectable at build time (see [Translations](docs/TRANSLATIONS.md)).

## Building and running

On Debian or Ubuntu:

```bash
sudo apt-get install build-essential cmake ninja-build gcc-mingw-w64-x86-64 mtools dosfstools \
    imagemagick perl python3 glslc qemu-system-x86 ovmf
```

The kernel is built with the freestanding x86_64-elf cross toolchain: run `scripts/build_cross_toolchains.sh` once (it installs to `/usr/cross`, using the same gcc commit as your system compiler on Arch). Without the toolchains, `--preset host` builds the same thing with the system compiler into `build/host`.

The image is fat: the data fork of the `System` file (the "Lazarus Kernel", merged with the System resources as in classic Mac OS) holds the x86_64, aarch64 and riscv64 kernels (`scripts/mkfat.pl`, format in `efi/fatkernel.h`), and the EFI System Partition carries all three UEFI loaders (`BOOTX64.EFI`, `BOOTAA64.EFI`, `BOOTRISCV64.EFI`), so the same `disk.img` boots on whichever CPU's firmware it is given. The `default` preset builds all three (the aarch64 and riscv64 parts are sub-builds under `build/default/arm64` and `riscv64`); `--target qemu` boots it as x86_64, `--target qemu-arm64` and `--target qemu-riscv64` as the others (needs `qemu-system-aarch64`/`-riscv64` and the `edk2-aarch64`/`edk2-riscv64` firmware). `--preset host` builds an x86_64-only image.

Shared libraries are fat too: a fat PEF64 file (`scripts/mkfatpef.pl`) holds one fragment per CPU in its data fork and a `cfrg` member for each (`LO64` x86-64, `LA64` aarch64, `LR64` riscv64); the Code Fragment Manager loads the member of the CPU it runs on. `AppearanceLib` is the first. The riscv64 fragments are linked with `lld` until the riscv64 toolchain is rebuilt with `scripts/build_cross_toolchains.sh riscv64` (which now enables `-shared` in its binutils).

Each other CPU can also be built alone, in its own folder, and booted directly without firmware: `cmake --preset arm64` or `riscv64`, build, then `--target run`.

The aarch64 kernel is a separate build: `cmake --preset arm64 && cmake --build --preset arm64` (into `build/arm64`), then `--target qemu` boots it through the edk2 firmware with the aarch64 UEFI loader (`efi/aarch64`) on a FAT ESP. This needs `qemu-system-aarch64` and the `edk2-aarch64` firmware.

The riscv64 kernel is built the same way: `cmake --preset riscv64 && cmake --build --preset riscv64`, then `--target run` boots it directly under OpenSBI with `qemu-system-riscv64`, and `--target qemu` boots it through the edk2 firmware with the riscv64 UEFI loader (`efi/riscv64`).

```bash
cmake --preset default                       # configure (build/default)
cmake --build --preset default               # the bootable UEFI disk image: build/default/disk.img
cmake --build --preset default --target qemu # build it and boot it in QEMU with OVMF
```

The serial console of the kernel goes to the terminal that ran the `qemu` target. Six `USER: expected fail` lines during boot are the ring-3 self-tests, meant to fail (a real fault logs `USER: fault`). See [Getting Started](docs/GETTING_STARTED.md) for details, other distributions, and extra QEMU flags.

A fresh clone builds as it is. Each bundled application keeps its icons and bundle resources next to its source, in `src/Apps/<Name>/resources/`.

## The quality gate

LazarusOS builds as C23 under a strict gate: bad practice fails the build the same way an error does, and the gate flags are never bypassed. Four-character codes use `FOURCC(...)`, on-disk data is big-endian, and one project lives in one folder. The rules, with the reasons, are in [CLAUDE.md](CLAUDE.md) under "The Beerus Policy". The `lint` target checks the things the compiler can't.

## Roadmap

Planned, in rough order:

1. A shared USB HID layer, then UHCI, OHCI and EHCI drivers, so a keyboard and mouse work on any machine, not only through xHCI.
2. A split of the file system: a built-in boot reader plus a loadable HFS and HFS+ driver, with HFS-wrapper support.
3. Read-only NTFS, exFAT with AppleDouble forks, and Linux file systems for reading other volumes.
4. More of the classic applications, and the remaining Finder pieces now being moved to ring 3 ([Finder to ring 3](docs/FINDER_RING3_MIGRATION.md)).
5. Qubes OS support: run as a Xen guest (standalone HVM first, then the Xen platform pieces, qrexec for copy and file transfer between qubes, and the GUI agent so each window appears on the Qubes desktop). Testing waits for a stable enough build and a Qubes machine.
6. Drivers for more hardware, beyond QEMU's virtual devices: Intel HDA audio (the backend is a stub today), and native storage, network and graphics drivers, picked by what real machines need.
7. Native Steam Deck support, as the first real-hardware target: boot from USB or the SD card, the built-in screen (a portrait panel, so rotated), the controller and touchscreen as input, then NVMe and the SD card reader, then audio, then Wi-Fi.

## Documentation

Everything is indexed in [docs/INDEX.md](docs/INDEX.md). Useful starting points: [Getting Started](docs/GETTING_STARTED.md), [Contributing](docs/CONTRIBUTING.md), [Memory Management](docs/MEMORY_MANAGEMENT.md), and the per-component notes in `docs/components/`. Older planning and audit documents are kept in [docs/archive](docs/archive/) for reference; they describe an earlier state of the project.

## Legal

LazarusOS is a clean-room reimplementation built from public documentation and black-box observation. No Apple source code was used (the icon resources under `src/Apps/*/resources/` were extracted from classic Macintosh software; see [NOTICE.md](NOTICE.md)). "Macintosh", "System 7", "QuickDraw" and related names are trademarks of Apple Inc.; this project is not affiliated with, endorsed by or sponsored by Apple. Licensed under the GNU General Public License, version 3 or any later version ([LICENSE](LICENSE)); third-party parts and the project's MIT-licensed origins are listed in [NOTICE.md](NOTICE.md).

## Acknowledgments

The original System 7 reimplementation this grew out of, the authors of *Inside Macintosh*, and the classic Mac preservation community, including the Macintosh Garden and 68k.news archives.

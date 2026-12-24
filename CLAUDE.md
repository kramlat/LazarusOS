# Working on LazarusOS with Claude Code

Guidance for Claude Code (CLI, IDE or web) and for human contributors. LazarusOS is a classic-Macintosh-style OS for x86_64 UEFI machines; see [README.md](README.md) for what it is and [docs/INDEX.md](docs/INDEX.md) for the documentation.

## Build and run

```bash
cmake --preset default                         # configure into build/default (Ninja); presets: default, debug, release, segloader-test
cmake --build --preset default                 # the bootable UEFI disk image: build/default/disk.img
cmake --build --preset default --target qemu   # boot it in QEMU with OVMF (serial log in the terminal)
cmake --build --preset default --target lint   # checks the compiler can't do (scripts/lint.pl); lint-strict fails on findings
cmake --preset default -DLAZARUS_LOCALES="fr;de"   # extra languages; every option is a LAZARUS_* cache variable (cmake -L)
# Deleting build/<preset> also deletes OVMF_VARS.fd, i.e. the saved PRAM (resolution, volume); the clean target does not.
```

A good boot reaches the desktop and logs six `USER: expected fail` lines (ring-3 self-tests, meant to fail; a `USER: fault` line is a real crash). Verify every change by booting it in QEMU.

## Layout

```
efi/        UEFI loader (builds with mingw; reads kernel + Toolbox ROM, exposes LoaderServices: PRAM, time, reset)
include/    public headers, by subsystem
src/        kernel and Toolbox by subsystem; src/Apps/<Name>/ holds each application
src/Platform/x86_64/  HAL: boot, PCI, xHCI/EHCI/UHCI, virtio (gpu, sound), PRAM, toolbox_bridge.c
tests/user/ ring-3 code; the Finder is tests/user/userhello.c
scripts/    build-time generators and tools (Perl preferred; elf2pef.pl, mkrsrc.pl, rsrcpick.pl ...)
CMakeLists.txt, CMakePresets.json, cmake/   the build: source lists in cmake/Sources.cmake, the disk image step in cmake/MakeDisk.cmake
resources/  artwork, strings, device trees (part of it is gitignored / local-only)
docs/       documentation; docs/archive holds older planning papers (do not treat as current)
```

## Architecture notes that save time

- **Ring 3.** The Finder and the applications run in user mode as PEF fragments (built as ELF, converted by `scripts/elf2pef.pl`, importing from `InterfaceLib`). They reach the Toolbox through the user toolbox bridge: add an `enum UT_*` entry in `include/Platform/UserToolbox.h`, the matching case and the **positional** name in `kUserToolboxNames` in `src/Platform/x86_64/toolbox_bridge.c`, and a declaration in `include/Platform/UserAPI.h`. Ring-3 apps cannot use `memcpy` (no import): copy by hand.
- **The Finder is ring 3** (`tests/user/userhello.c`); the kernel's `src/Finder/folder_window.c` is only reached through the bridge. Decisions such as drag and drop are made in the ring-3 code, and work that can't happen inside a syscall (launching) is queued through `UserToolbox_SyncMenuBar`. See [docs/FINDER_RING3_MIGRATION.md](docs/FINDER_RING3_MIGRATION.md).
- **Applications** that sit in `System Folder:Apple Menu Items` (Scrapbook, Jigsaw Puzzle) are seeded in `src/FS/vfs.c`; documents open in their creator's application through `Finder_OpenDocWithApp`.
- **Icons**: `Icon_ResolveForNode` resolves them; an alias wears its original's icon.
- **PRAM** lives in an EFI variable (`src/Platform/x86_64/pram.c`, loader side in `efi/bootx86_64.c`). It survives reboots in QEMU only if the variable store is kept (the `qemu` target keeps `build/<preset>/OVMF_VARS.fd`).
- **Display**: virtio-gpu with live mode setting (`src/Display/DisplayManager.c`).
- **USB**: only xHCI has working HID today (including an absolute tablet). EHCI and UHCI are stubs, OHCI is missing. Plan: shared HID layer, then UHCI, OHCI, EHCI.
- **Resources** under `resources/` are partly local-only. Per-app resource files are built from them (for example with `scripts/rsrcpick.pl`); code must still work when an optional resource is absent.

## Testing

- Boot in QEMU and look at the serial log; do not claim a change works from a clean compile alone.
- Say what you tested and what you did not. QEMU passing is not real-hardware passing, and only one real machine has been confirmed.
- A QEMU monitor (`-monitor unix:...`) with `sendkey`, `mouse_move`, `mouse_button` and `screendump` is enough to script UI checks; menus and dialogs often need real mouse clicks, not keys.

## Style

- Comments explain why, not what. `HACK:` and `TODO:` mark known weak spots.
- No `malloc`/`free` in kernel or application code; see [docs/MEMORY_MANAGEMENT.md](docs/MEMORY_MANAGEMENT.md).
- Do not define things nothing uses.
- Where a feature is not built yet, call it deferred, not missing.

## The Beerus Policy (build quality gate)

The OS is the first code a machine runs; it must be the purest code on the system next to the compiler. Anything that would make a senior C engineer wince fails the build, exactly like a warning under `-Werror`.

- **Standard**: C23 (`-std=c2x`). Legacy headers that aren't C23-clean get `[[deprecated("use X")]]` with the C23 alternative named.
- **Poor practice is worse than an error**: `-Werror=all` is the floor, not the bar. Gate flags live in `LZ_WARNINGS` in `CMakeLists.txt` (missing-prototypes, old-style-definition, write-strings, pointer-sign, sign-compare, switch-default, unused-parameter, ...).
- **Never bypass**: no `WERROR=` for images you keep, no blanket `-Wno-*`. When the gate breaks the build, fix the cause and verify stability/features are equal or better (QEMU boot check).
- **Four-character codes**: always `FOURCC('T','E','X','T')` (SystemTypes.h), never `'TEXT'`. It is an integer constant expression with the same big-endian value, so `-Wmultichar` is enforced with no exception. Never put non-ASCII in a char constant (use `U'x'` or a string).
- **On-disk data is big-endian** (Mac/HFS convention), whatever the host. Never `FSWrite`/`VFS_WriteFile`/`fwrite` a struct or a multi-byte variable directly, and never `memcpy` a `char[4]` to/from an `OSType`. Use `be16/be32_read/write` from `FS/hfs_endian.h` on explicit byte buffers, with a fixed record size (no `long`, no padding, no pointers). Print OSTypes with `OSTypeToStr(t).s`, never `(char*)&t`.
- **One project, one folder**: an app's kernel and ring-3 sources share one directory (`src/Apps/MacPaint/`, `src/Apps/SimpleText/`), and one public header (`include/Apps/<Name>.h`). No `*App/` twins, no second header for the same module.
- **The `lint` target** (`scripts/lint.pl`) checks what the compiler can't: twin folders (`Foo`/`FooManager`/`FooApp`), duplicate header names, `#include` in comments, `#if 0`, file-scope `extern` in `.c`, raw struct writes to disk, `(char*)&osType`. It is not yet part of the default build because the tree still has findings; it becomes `--strict` and a build dependency when it reaches zero. A reviewed line may carry `lint:ok` plus the reason.
- **Deliberate exceptions** (documented, every one is a hole): only the vendored `stb_truetype.h`, wrapped in `#pragma GCC diagnostic`. Adding an exception needs an explicit reason here.
- **Roadmap**: `-Wredundant-decls`, `-Wnested-externs`, shared ring-3 API header, the `lint` target for what the compiler can't see (file-scope `extern` in `.c`, `#if 0`, dead code after `return`, `#include` inside comments, const-laundering casts).

## Documentation

Keep [README.md](README.md), [docs/GETTING_STARTED.md](docs/GETTING_STARTED.md) and [docs/INDEX.md](docs/INDEX.md) in step with the code. Older papers are in `docs/archive/` and describe earlier states; do not cite them as current.

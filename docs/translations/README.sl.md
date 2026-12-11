# LazarusOS

**[English](../../README.md)** | [docs/TRANSLATIONS.md](../TRANSLATIONS.md)

LazarusOS je nadaljevanje klasičnega operacijskega sistema Macintosh za sodobne 64-bitne računalnike. Zažene se na strojih x86_64 z UEFI, nariše namizje v slogu System 7 s Toolboxom, napisanim iz nič, ter lasten Finder in aplikacije izvaja kot procese v uporabniškem načinu.

> Stanje: eksperimentalno. Zažene se do delujočega namizja v QEMU in vsaj na enem pravem računalniku, a je podpora strojni opremi ozka in številni deli so nedokončani.

## Gradnja in zagon

Secure Boot mora biti izklopljen.

```bash
sudo apt-get install build-essential cmake ninja-build gcc-mingw-w64-x86-64 mtools dosfstools \
    imagemagick perl python3 qemu-system-x86 ovmf
cmake --preset default
cmake --build --preset default
cmake --build --preset default --target qemu
```

Popolna dokumentacija in podrobnosti (v angleščini): [README](../../README.md), [Getting Started](../GETTING_STARTED.md)

Licenca: GPL-3.0-or-later. ([LICENSE](../../LICENSE), [NOTICE](../../NOTICE.md))

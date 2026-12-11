# LazarusOS

**[English](../../README.md)** | [docs/TRANSLATIONS.md](../TRANSLATIONS.md)

LazarusOS je nastavak klasičnog operativnog sistema Macintosh za savremene 64-bitne računare. Pokreće se na mašinama x86_64 sa UEFI-jem, crta radnu površinu u stilu System 7 sa Toolboxom napisanim od nule i vlastiti Finder i aplikacije izvršava kao procese u korisničkom režimu.

> Stanje: eksperimentalno. Podiže se do radne površine u QEMU-u i na barem jednom stvarnom računaru, ali je podrška za hardver slaba i mnogi dijelovi nijesu dovršeni.

## Izgradnja i pokretanje

Secure Boot mora biti isključen.

```bash
sudo apt-get install build-essential cmake ninja-build gcc-mingw-w64-x86-64 mtools dosfstools \
    imagemagick perl python3 qemu-system-x86 ovmf
cmake --preset default
cmake --build --preset default
cmake --build --preset default --target qemu
```

Potpuna dokumentacija i detalji (na engleskom): [README](../../README.md), [Getting Started](../GETTING_STARTED.md)

Licenca: GPL-3.0-or-later. ([LICENSE](../../LICENSE), [NOTICE](../../NOTICE.md))

# LazarusOS

**[English](../../README.md)** | [docs/TRANSLATIONS.md](../TRANSLATIONS.md)

LazarusOS is een voortzetting van het klassieke Macintosh-besturingssysteem voor moderne 64-bits pc's. Het start op x86_64-machines met UEFI, tekent een bureaublad in System 7-stijl met een van de grond af geschreven Toolbox en draait zijn eigen Finder en programma's als processen in gebruikersmodus.

> Status: experimenteel. Het start tot een werkend bureaublad in QEMU en op minstens één echte machine, maar de hardwaredekking is dun en veel onderdelen zijn onvolledig.

## Bouwen en starten

Secure Boot moet uit staan.

```bash
sudo apt-get install build-essential cmake ninja-build gcc-mingw-w64-x86-64 mtools dosfstools \
    imagemagick perl python3 qemu-system-x86 ovmf
cmake --preset default
cmake --build --preset default
cmake --build --preset default --target qemu
```

Volledige documentatie en details (in het Engels): [README](../../README.md), [Getting Started](../GETTING_STARTED.md)

Licentie: GPL-3.0-or-later. ([LICENSE](../../LICENSE), [NOTICE](../../NOTICE.md))

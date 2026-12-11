# LazarusOS

**[English](../../README.md)** | [docs/TRANSLATIONS.md](../TRANSLATIONS.md)

LazarusOS je pokračování klasického operačního systému Macintosh pro moderní 64bitové počítače. Startuje na strojích x86_64 s UEFI, kreslí plochu ve stylu System 7 s Toolboxem napsaným od základu a vlastní Finder i aplikace spouští jako procesy v uživatelském režimu.

> Stav: experimentální. Nastartuje do fungující plochy v QEMU a nejméně na jednom skutečném počítači, ale podpora hardwaru je úzká a mnoho částí je nedokončených.

## Sestavení a spuštění

Secure Boot musí být vypnutý.

```bash
sudo apt-get install build-essential cmake ninja-build gcc-mingw-w64-x86-64 mtools dosfstools \
    imagemagick perl python3 qemu-system-x86 ovmf
cmake --preset default
cmake --build --preset default
cmake --build --preset default --target qemu
```

Úplná dokumentace a podrobnosti (anglicky): [README](../../README.md), [Getting Started](../GETTING_STARTED.md)

Licence: GPL-3.0-or-later. ([LICENSE](../../LICENSE), [NOTICE](../../NOTICE.md))

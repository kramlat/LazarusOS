# LazarusOS

**[English](../../README.md)** | [docs/TRANSLATIONS.md](../TRANSLATIONS.md)

LazarusOS yra klasikinės Macintosh operacinės sistemos tęsinys šiuolaikiniams 64 bitų kompiuteriams. Ji paleidžiama x86_64 kompiuteriuose su UEFI, nupiešia System 7 stiliaus darbalaukį su nuo nulio parašytu Toolbox ir savo Finder bei programas vykdo kaip naudotojo režimo procesus.

> Būsena: eksperimentinė. Ji paleidžiama iki veikiančio darbalaukio QEMU ir bent viename tikrame kompiuteryje, tačiau aparatinės įrangos palaikymas siauras, o daug dalių nebaigta.

## Kūrimas ir paleidimas

Secure Boot turi būti išjungtas.

```bash
sudo apt-get install build-essential cmake ninja-build gcc-mingw-w64-x86-64 mtools dosfstools \
    imagemagick perl python3 qemu-system-x86 ovmf
cmake --preset default
cmake --build --preset default
cmake --build --preset default --target qemu
```

Pilna dokumentacija ir išsami informacija (anglų kalba): [README](../../README.md), [Getting Started](../GETTING_STARTED.md)

Licencija: GPL-3.0-or-later. ([LICENSE](../../LICENSE), [NOTICE](../../NOTICE.md))

# LazarusOS

**[English](../../README.md)** | [docs/TRANSLATIONS.md](../TRANSLATIONS.md)

LazarusOS ir klasiskās Macintosh operētājsistēmas turpinājums mūsdienu 64 bitu datoriem. Tā startē x86_64 datoros ar UEFI, zīmē System 7 stila darbvirsmu ar no nulles rakstītu Toolbox un savu Finder un lietotnes izpilda kā lietotāja režīma procesus.

> Statuss: eksperimentāls. Tā startē līdz darbojošai darbvirsmai QEMU un vismaz vienā īstā datorā, taču aparatūras atbalsts ir šaurs un daudzas daļas nav pabeigtas.

## Būvēšana un palaišana

Secure Boot jābūt izslēgtam.

```bash
sudo apt-get install build-essential cmake ninja-build gcc-mingw-w64-x86-64 mtools dosfstools \
    imagemagick perl python3 qemu-system-x86 ovmf
cmake --preset default
cmake --build --preset default
cmake --build --preset default --target qemu
```

Pilna dokumentācija un detaļas (angliski): [README](../../README.md), [Getting Started](../GETTING_STARTED.md)

Licence: GPL-3.0-or-later. ([LICENSE](../../LICENSE), [NOTICE](../../NOTICE.md))

# LazarusOS

**[English](../../README.md)** | [docs/TRANSLATIONS.md](../TRANSLATIONS.md)

LazarusOS er framhald klassíska Macintosh-stýrikerfisins fyrir nútíma 64 bita tölvur. Það ræsir á x86_64 vélum með UEFI, teiknar skjáborð í stíl System 7 með Toolbox sem er skrifaður frá grunni og keyrir sinn eigin Finder og forrit sem ferli í notandaham.

> Staða: tilraunakennt. Það ræsir upp í virkt skjáborð í QEMU og á að minnsta kosti einni raunverulegri vél, en vélbúnaðarstuðningur er takmarkaður og margt er ókláraðt.

## Smíði og keyrsla

Slökkva verður á Secure Boot.

```bash
sudo apt-get install build-essential cmake ninja-build gcc-mingw-w64-x86-64 mtools dosfstools \
    imagemagick perl python3 qemu-system-x86 ovmf
cmake --preset default
cmake --build --preset default
cmake --build --preset default --target qemu
```

Full skjölun og nánari upplýsingar (á ensku): [README](../../README.md), [Getting Started](../GETTING_STARTED.md)

Leyfi: GPL-3.0-or-later. ([LICENSE](../../LICENSE), [NOTICE](../../NOTICE.md))

# LazarusOS

**[English](../../README.md)** | [docs/TRANSLATIONS.md](../TRANSLATIONS.md)

LazarusOS е продолжение на класичниот оперативен систем Macintosh за модерни 64-битни компјутери. Стартува на машини x86_64 со UEFI, исцртува работна површина во стилот на System 7 со Toolbox напишан од нула и ги извршува сопствениот Finder и апликациите како процеси во кориснички режим.

> Состојба: експериментално. Стартува до работна површина што функционира во QEMU и на барем една вистинска машина, но поддршката за хардвер е ограничена и многу делови се недовршени.

## Изградба и стартување

Secure Boot мора да биде исклучен.

```bash
sudo apt-get install build-essential cmake ninja-build gcc-mingw-w64-x86-64 mtools dosfstools \
    imagemagick perl python3 qemu-system-x86 ovmf
cmake --preset default
cmake --build --preset default
cmake --build --preset default --target qemu
```

Целосна документација и детали (на англиски): [README](../../README.md), [Getting Started](../GETTING_STARTED.md)

Лиценца: GPL-3.0-or-later. ([LICENSE](../../LICENSE), [NOTICE](../../NOTICE.md))

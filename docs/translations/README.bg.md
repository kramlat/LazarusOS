# LazarusOS

**[English](../../README.md)** | [docs/TRANSLATIONS.md](../TRANSLATIONS.md)

LazarusOS е продължение на класическата операционна система Macintosh за съвременни 64-битови компютри. Стартира на x86_64 машини с UEFI, рисува работен плот в стила на System 7 с Toolbox, написан от нулата, и изпълнява собствения си Finder и приложения като процеси в потребителски режим.

> Състояние: експериментално. Стига до работещ работен плот в QEMU и поне на една реална машина, но поддръжката на хардуер е ограничена и много части са незавършени.

## Изграждане и стартиране

Secure Boot трябва да е изключен.

```bash
sudo apt-get install build-essential cmake ninja-build gcc-mingw-w64-x86-64 mtools dosfstools \
    imagemagick perl python3 qemu-system-x86 ovmf
cmake --preset default
cmake --build --preset default
cmake --build --preset default --target qemu
```

Пълна документация и подробности (на английски): [README](../../README.md), [Getting Started](../GETTING_STARTED.md)

Лиценз: GPL-3.0-or-later. ([LICENSE](../../LICENSE), [NOTICE](../../NOTICE.md))

# LazarusOS

**[English](../../README.md)** | [docs/TRANSLATIONS.md](../TRANSLATIONS.md)

LazarusOS — продолжение классической операционной системы Macintosh для современных 64-разрядных компьютеров. Она загружается на машинах x86_64 с UEFI, рисует рабочий стол в стиле System 7 с Toolbox, написанным с нуля, и запускает собственный Finder и приложения как процессы в пользовательском режиме.

> Состояние: экспериментальное. Система загружается до работающего рабочего стола в QEMU и по меньшей мере на одной реальной машине, но поддержка оборудования ограничена, а многие части не завершены.

## Сборка и запуск

Secure Boot должен быть отключён.

```bash
sudo apt-get install build-essential cmake ninja-build gcc-mingw-w64-x86-64 mtools dosfstools \
    imagemagick perl python3 qemu-system-x86 ovmf
cmake --preset default
cmake --build --preset default
cmake --build --preset default --target qemu
```

Полная документация и подробности (на английском): [README](../../README.md), [Getting Started](../GETTING_STARTED.md)

Лицензия: GPL-3.0-or-later. ([LICENSE](../../LICENSE), [NOTICE](../../NOTICE.md))

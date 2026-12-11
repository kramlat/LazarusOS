# LazarusOS

**[English](../../README.md)** | [docs/TRANSLATIONS.md](../TRANSLATIONS.md)

LazarusOS jest kontynuacją klasycznego systemu operacyjnego Macintosh dla nowoczesnych 64-bitowych komputerów. Uruchamia się na maszynach x86_64 z UEFI, rysuje pulpit w stylu System 7 z Toolboxem napisanym od zera oraz uruchamia własny Finder i aplikacje jako procesy w trybie użytkownika.

> Stan: eksperymentalny. Uruchamia się do działającego pulpitu w QEMU i na co najmniej jednym prawdziwym komputerze, ale obsługa sprzętu jest wąska, a wiele elementów jest niedokończonych.

## Budowanie i uruchamianie

Secure Boot musi być wyłączony.

```bash
sudo apt-get install build-essential cmake ninja-build gcc-mingw-w64-x86-64 mtools dosfstools \
    imagemagick perl python3 qemu-system-x86 ovmf
cmake --preset default
cmake --build --preset default
cmake --build --preset default --target qemu
```

Pełna dokumentacja i szczegóły (po angielsku): [README](../../README.md), [Getting Started](../GETTING_STARTED.md)

Licencja: GPL-3.0-or-later. ([LICENSE](../../LICENSE), [NOTICE](../../NOTICE.md))

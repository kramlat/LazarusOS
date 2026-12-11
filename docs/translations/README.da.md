# LazarusOS

**[English](../../README.md)** | [docs/TRANSLATIONS.md](../TRANSLATIONS.md)

LazarusOS er en videreførelse af det klassiske Macintosh-operativsystem til moderne 64-bit-pc'er. Det starter på x86_64-maskiner med UEFI, tegner et skrivebord i System 7-stil med en Toolbox skrevet fra bunden og kører sin egen Finder og sine egne programmer som brugertilstandsprocesser.

> Status: eksperimentel. Det starter op til et fungerende skrivebord i QEMU og på mindst én rigtig maskine, men hardwaredækningen er tynd, og mange dele er ufuldstændige.

## Byg og kør

Secure Boot skal være slået fra.

```bash
sudo apt-get install build-essential cmake ninja-build gcc-mingw-w64-x86-64 mtools dosfstools \
    imagemagick perl python3 qemu-system-x86 ovmf
cmake --preset default
cmake --build --preset default
cmake --build --preset default --target qemu
```

Fuld dokumentation og detaljer (på engelsk): [README](../../README.md), [Getting Started](../GETTING_STARTED.md)

Licens: GPL-3.0-or-later. ([LICENSE](../../LICENSE), [NOTICE](../../NOTICE.md))

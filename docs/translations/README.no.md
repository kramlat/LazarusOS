# LazarusOS

**[English](../../README.md)** | [docs/TRANSLATIONS.md](../TRANSLATIONS.md)

LazarusOS er en videreføring av det klassiske Macintosh-operativsystemet for moderne 64-biters PC-er. Det starter på x86_64-maskiner med UEFI, tegner et skrivebord i System 7-stil med en Toolbox skrevet fra bunnen av og kjører sin egen Finder og egne programmer som brukermodusprosesser.

> Status: eksperimentelt. Det starter opp til et fungerende skrivebord i QEMU og på minst én ekte maskin, men maskinvaredekningen er tynn og mange deler er ufullstendige.

## Bygg og kjør

Secure Boot må være slått av.

```bash
sudo apt-get install build-essential cmake ninja-build gcc-mingw-w64-x86-64 mtools dosfstools \
    imagemagick perl python3 qemu-system-x86 ovmf
cmake --preset default
cmake --build --preset default
cmake --build --preset default --target qemu
```

Full dokumentasjon og detaljer (på engelsk): [README](../../README.md), [Getting Started](../GETTING_STARTED.md)

Lisens: GPL-3.0-or-later. ([LICENSE](../../LICENSE), [NOTICE](../../NOTICE.md))

# LazarusOS

**[English](../../README.md)** | [docs/TRANSLATIONS.md](../TRANSLATIONS.md)

LazarusOS är en fortsättning på det klassiska Macintosh-operativsystemet för moderna 64-bitars-datorer. Det startar på x86_64-maskiner med UEFI, ritar ett skrivbord i System 7-stil med en Toolbox skriven från grunden och kör sin egen Finder och sina egna program som processer i användarläge.

> Status: experimentell. Det startar till ett fungerande skrivbord i QEMU och på minst en riktig maskin, men hårdvarustödet är tunt och många delar är ofullständiga.

## Bygga och köra

Secure Boot måste vara avstängt.

```bash
sudo apt-get install build-essential cmake ninja-build gcc-mingw-w64-x86-64 mtools dosfstools \
    imagemagick perl python3 qemu-system-x86 ovmf
cmake --preset default
cmake --build --preset default
cmake --build --preset default --target qemu
```

Fullständig dokumentation och detaljer (på engelska): [README](../../README.md), [Getting Started](../GETTING_STARTED.md)

Licens: GPL-3.0-or-later. ([LICENSE](../../LICENSE), [NOTICE](../../NOTICE.md))

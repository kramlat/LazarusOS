# LazarusOS

**[English](../../README.md)** | [docs/TRANSLATIONS.md](../TRANSLATIONS.md)

LazarusOS je nastavak klasičnog operacijskog sustava Macintosh za moderna 64-bitna računala. Pokreće se na strojevima x86_64 s UEFI-jem, crta radnu površinu u stilu System 7 s Toolboxom napisanim od nule te vlastiti Finder i aplikacije izvodi kao procese u korisničkom načinu.

> Stanje: eksperimentalno. Podiže se do radne površine u QEMU-u i na barem jednom stvarnom računalu, ali je podrška za hardver slaba i mnogi dijelovi nisu dovršeni.

## Izgradnja i pokretanje

Secure Boot mora biti isključen.

```bash
sudo apt-get install build-essential cmake ninja-build gcc-mingw-w64-x86-64 mtools dosfstools \
    imagemagick perl python3 qemu-system-x86 ovmf
cmake --preset default
cmake --build --preset default
cmake --build --preset default --target qemu
```

Cjelovita dokumentacija i pojedinosti (na engleskom): [README](../../README.md), [Getting Started](../GETTING_STARTED.md)

Licenca: GPL-3.0-or-later. ([LICENSE](../../LICENSE), [NOTICE](../../NOTICE.md))

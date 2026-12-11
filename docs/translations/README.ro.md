# LazarusOS

**[English](../../README.md)** | [docs/TRANSLATIONS.md](../TRANSLATIONS.md)

LazarusOS este continuarea sistemului de operare Macintosh clasic pentru calculatoarele moderne pe 64 de biți. Pornește pe mașini x86_64 cu UEFI, desenează un desktop în stilul System 7 cu un Toolbox scris de la zero și își rulează propriul Finder și aplicațiile ca procese în mod utilizator.

> Stare: experimental. Pornește până la un desktop funcțional în QEMU și pe cel puțin o mașină reală, dar acoperirea hardware este redusă și multe părți sunt incomplete.

## Compilare și rulare

Secure Boot trebuie dezactivat.

```bash
sudo apt-get install build-essential cmake ninja-build gcc-mingw-w64-x86-64 mtools dosfstools \
    imagemagick perl python3 qemu-system-x86 ovmf
cmake --preset default
cmake --build --preset default
cmake --build --preset default --target qemu
```

Documentație completă și detalii (în engleză): [README](../../README.md), [Getting Started](../GETTING_STARTED.md)

Licență: GPL-3.0-or-later. ([LICENSE](../../LICENSE), [NOTICE](../../NOTICE.md))

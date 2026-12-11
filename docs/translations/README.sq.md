# LazarusOS

**[English](../../README.md)** | [docs/TRANSLATIONS.md](../TRANSLATIONS.md)

LazarusOS është vazhdim i sistemit operativ klasik Macintosh për kompjuterët modernë 64-bit. Niset në makina x86_64 me UEFI, vizaton një desktop në stilin e System 7 me një Toolbox të shkruar nga e para dhe e ekzekuton Finder-in dhe aplikacionet e veta si procese në modalitetin e përdoruesit.

> Gjendja: eksperimentale. Niset deri te një desktop funksional në QEMU dhe në të paktën një makinë reale, por mbulimi i harduerit është i kufizuar dhe shumë pjesë janë të paplota.

## Ndërtimi dhe nisja

Secure Boot duhet të jetë i çaktivizuar.

```bash
sudo apt-get install build-essential cmake ninja-build gcc-mingw-w64-x86-64 mtools dosfstools \
    imagemagick perl python3 qemu-system-x86 ovmf
cmake --preset default
cmake --build --preset default
cmake --build --preset default --target qemu
```

Dokumentacioni i plotë dhe detajet (në anglisht): [README](../../README.md), [Getting Started](../GETTING_STARTED.md)

Licenca: GPL-3.0-or-later. ([LICENSE](../../LICENSE), [NOTICE](../../NOTICE.md))

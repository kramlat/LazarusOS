# LazarusOS

**[English](../../README.md)** | [docs/TRANSLATIONS.md](../TRANSLATIONS.md)

A LazarusOS a klasszikus Macintosh operációs rendszer folytatása modern 64 bites számítógépekre. UEFI-s x86_64 gépeken indul, System 7 stílusú asztalt rajzol a nulláról írt Toolbox segítségével, és saját Finderét és alkalmazásait felhasználói módú folyamatként futtatja.

> Állapot: kísérleti. QEMU-ban és legalább egy valódi gépen működő asztalig indul, de a hardvertámogatás szűk, és sok része befejezetlen.

## Fordítás és futtatás

A Secure Boot-ot ki kell kapcsolni.

```bash
sudo apt-get install build-essential cmake ninja-build gcc-mingw-w64-x86-64 mtools dosfstools \
    imagemagick perl python3 qemu-system-x86 ovmf
cmake --preset default
cmake --build --preset default
cmake --build --preset default --target qemu
```

Teljes dokumentáció és részletek (angolul): [README](../../README.md), [Getting Started](../GETTING_STARTED.md)

Licenc: GPL-3.0-or-later. ([LICENSE](../../LICENSE), [NOTICE](../../NOTICE.md))

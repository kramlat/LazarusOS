# LazarusOS

**[English](../../README.md)** | [docs/TRANSLATIONS.md](../TRANSLATIONS.md)

LazarusOS je pokračovaním klasického operačného systému Macintosh pre moderné 64-bitové počítače. Štartuje na strojoch x86_64 s UEFI, kreslí plochu v štýle System 7 s Toolboxom napísaným od základov a vlastný Finder a aplikácie spúšťa ako procesy v používateľskom režime.

> Stav: experimentálny. Naštartuje do fungujúcej plochy v QEMU a aspoň na jednom skutočnom počítači, ale podpora hardvéru je úzka a mnohé časti sú nedokončené.

## Zostavenie a spustenie

Secure Boot musí byť vypnutý.

```bash
sudo apt-get install build-essential cmake ninja-build gcc-mingw-w64-x86-64 mtools dosfstools \
    imagemagick perl python3 qemu-system-x86 ovmf
cmake --preset default
cmake --build --preset default
cmake --build --preset default --target qemu
```

Úplná dokumentácia a podrobnosti (po anglicky): [README](../../README.md), [Getting Started](../GETTING_STARTED.md)

Licencia: GPL-3.0-or-later. ([LICENSE](../../LICENSE), [NOTICE](../../NOTICE.md))

# LazarusOS

**[English](../../README.md)** | [docs/TRANSLATIONS.md](../TRANSLATIONS.md)

LazarusOS ist die Fortsetzung des klassischen Macintosh-Betriebssystems für moderne 64-Bit-PCs. Es startet auf x86_64-Rechnern mit UEFI, zeichnet einen Desktop im Stil von System 7 mit einer von Grund auf neu geschriebenen Toolbox und führt den eigenen Finder und die Programme als Prozesse im Benutzermodus aus.

> Status: experimentell. Es startet in QEMU und auf mindestens einem echten Rechner bis zu einem funktionierenden Desktop, aber die Hardware-Abdeckung ist dünn und vieles ist unvollständig.

## Bauen und starten

Secure Boot muss ausgeschaltet sein.

```bash
sudo apt-get install build-essential cmake ninja-build gcc-mingw-w64-x86-64 mtools dosfstools \
    imagemagick perl python3 qemu-system-x86 ovmf
cmake --preset default
cmake --build --preset default
cmake --build --preset default --target qemu
```

Vollständige Dokumentation und Details (auf Englisch): [README](../../README.md), [Getting Started](../GETTING_STARTED.md)

Lizenz: GPL-3.0-or-later. ([LICENSE](../../LICENSE), [NOTICE](../../NOTICE.md))

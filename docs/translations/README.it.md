# LazarusOS

**[English](../../README.md)** | [docs/TRANSLATIONS.md](../TRANSLATIONS.md)

LazarusOS è la continuazione del sistema operativo Macintosh classico per i PC moderni a 64 bit. Si avvia su macchine x86_64 con UEFI, disegna una scrivania in stile System 7 con una Toolbox scritta da zero ed esegue il proprio Finder e le proprie applicazioni come processi in modalità utente.

> Stato: sperimentale. Si avvia fino a una scrivania funzionante in QEMU e su almeno una macchina reale, ma la copertura hardware è scarsa e molte parti sono incomplete.

## Compilare ed eseguire

Il Secure Boot deve essere disattivato.

```bash
sudo apt-get install build-essential cmake ninja-build gcc-mingw-w64-x86-64 mtools dosfstools \
    imagemagick perl python3 qemu-system-x86 ovmf
cmake --preset default
cmake --build --preset default
cmake --build --preset default --target qemu
```

Documentazione completa e dettagli (in inglese): [README](../../README.md), [Getting Started](../GETTING_STARTED.md)

Licenza: GPL-3.0-or-later. ([LICENSE](../../LICENSE), [NOTICE](../../NOTICE.md))

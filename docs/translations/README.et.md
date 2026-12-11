# LazarusOS

**[English](../../README.md)** | [docs/TRANSLATIONS.md](../TRANSLATIONS.md)

LazarusOS on klassikalise Macintoshi operatsioonisüsteemi jätk tänapäevastele 64-bitistele arvutitele. See käivitub UEFI-ga x86_64 masinatel, joonistab System 7 stiilis töölaua nullist kirjutatud Toolboxiga ja käitab oma Finderit ja rakendusi kasutajarežiimi protsessidena.

> Olek: katseline. See käivitub töötava töölauani QEMU-s ja vähemalt ühel päris masinal, kuid riistvaratugi on napp ja paljud osad on poolikud.

## Ehitamine ja käivitamine

Secure Boot peab olema välja lülitatud.

```bash
sudo apt-get install build-essential cmake ninja-build gcc-mingw-w64-x86-64 mtools dosfstools \
    imagemagick perl python3 qemu-system-x86 ovmf
cmake --preset default
cmake --build --preset default
cmake --build --preset default --target qemu
```

Täielik dokumentatsioon ja üksikasjad (inglise keeles): [README](../../README.md), [Getting Started](../GETTING_STARTED.md)

Litsents: GPL-3.0-or-later. ([LICENSE](../../LICENSE), [NOTICE](../../NOTICE.md))

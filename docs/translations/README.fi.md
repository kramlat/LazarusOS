# LazarusOS

**[English](../../README.md)** | [docs/TRANSLATIONS.md](../TRANSLATIONS.md)

LazarusOS on klassisen Macintosh-käyttöjärjestelmän jatko nykyaikaisille 64-bittisille tietokoneille. Se käynnistyy UEFI-pohjaisilla x86_64-koneilla, piirtää System 7 -tyylisen työpöydän alusta asti kirjoitetulla Toolboxilla ja suorittaa oman Finderinsa ja sovelluksensa käyttäjätilan prosesseina.

> Tila: kokeellinen. Se käynnistyy toimivaan työpöytään QEMUssa ja ainakin yhdellä oikealla koneella, mutta laitteistotuki on suppea ja monet osat ovat keskeneräisiä.

## Rakentaminen ja ajaminen

Secure Boot on oltava pois päältä.

```bash
sudo apt-get install build-essential cmake ninja-build gcc-mingw-w64-x86-64 mtools dosfstools \
    imagemagick perl python3 qemu-system-x86 ovmf
cmake --preset default
cmake --build --preset default
cmake --build --preset default --target qemu
```

Täydet ohjeet ja yksityiskohdat (englanniksi): [README](../../README.md), [Getting Started](../GETTING_STARTED.md)

Lisenssi: GPL-3.0-or-later. ([LICENSE](../../LICENSE), [NOTICE](../../NOTICE.md))

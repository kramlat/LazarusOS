# LazarusOS

**[English](../../README.md)** | [docs/TRANSLATIONS.md](../TRANSLATIONS.md)

LazarusOS est la continuation du système d'exploitation Macintosh classique pour les PC 64 bits modernes. Il démarre sur des machines x86_64 avec UEFI, dessine un bureau dans le style de System 7 avec une Toolbox écrite de zéro, et exécute son propre Finder et ses applications comme processus en mode utilisateur.

> État : expérimental. Il démarre jusqu'à un bureau fonctionnel dans QEMU et sur au moins une machine réelle, mais la couverture matérielle est mince et beaucoup d'éléments sont incomplets.

## Compiler et lancer

Secure Boot doit être désactivé.

```bash
sudo apt-get install build-essential cmake ninja-build gcc-mingw-w64-x86-64 mtools dosfstools \
    imagemagick perl python3 qemu-system-x86 ovmf
cmake --preset default
cmake --build --preset default
cmake --build --preset default --target qemu
```

Documentation complète et détails (en anglais) : [README](../../README.md), [Getting Started](../GETTING_STARTED.md)

Licence : GPL-3.0-or-later. ([LICENSE](../../LICENSE), [NOTICE](../../NOTICE.md))

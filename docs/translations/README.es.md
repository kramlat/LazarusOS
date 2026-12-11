# LazarusOS

**[English](../../README.md)** | [docs/TRANSLATIONS.md](../TRANSLATIONS.md)

LazarusOS es una continuación del sistema operativo clásico Macintosh para PC modernos de 64 bits. Arranca en equipos x86_64 con UEFI, dibuja un escritorio al estilo de System 7 con un Toolbox escrito desde cero y ejecuta su propio Finder y sus aplicaciones como procesos en modo usuario.

> Estado: experimental. Arranca hasta un escritorio funcional en QEMU y en al menos una máquina real, pero la cobertura de hardware es escasa y muchas partes están incompletas.

## Compilar y ejecutar

Secure Boot debe estar desactivado.

```bash
sudo apt-get install build-essential cmake ninja-build gcc-mingw-w64-x86-64 mtools dosfstools \
    imagemagick perl python3 qemu-system-x86 ovmf
cmake --preset default
cmake --build --preset default
cmake --build --preset default --target qemu
```

Documentación completa y detalles (en inglés): [README](../../README.md), [Getting Started](../GETTING_STARTED.md)

Licencia: GPL-3.0-or-later. ([LICENSE](../../LICENSE), [NOTICE](../../NOTICE.md))

# LazarusOS

**[English](../../README.md)** | [docs/TRANSLATIONS.md](../TRANSLATIONS.md)

O LazarusOS é a continuação do sistema operacional Macintosh clássico para PCs modernos de 64 bits. Ele inicia em máquinas x86_64 com UEFI, desenha uma área de trabalho no estilo do System 7 com uma Toolbox escrita do zero e executa seu próprio Finder e seus aplicativos como processos em modo de usuário.

> Estado: experimental. Ele inicia até uma área de trabalho funcional no QEMU e em pelo menos uma máquina real, mas a cobertura de hardware é pequena e muitas partes estão incompletas.

## Compilar e executar

O Secure Boot deve estar desativado.

```bash
sudo apt-get install build-essential cmake ninja-build gcc-mingw-w64-x86-64 mtools dosfstools \
    imagemagick perl python3 qemu-system-x86 ovmf
cmake --preset default
cmake --build --preset default
cmake --build --preset default --target qemu
```

Documentação completa e detalhes (em inglês): [README](../../README.md), [Getting Started](../GETTING_STARTED.md)

Licença: GPL-3.0-or-later. ([LICENSE](../../LICENSE), [NOTICE](../../NOTICE.md))

# LazarusOS

**[English](../../README.md)** | [docs/TRANSLATIONS.md](../TRANSLATIONS.md)

LazarusOS — продовження класичної операційної системи Macintosh для сучасних 64-бітних комп'ютерів. Вона завантажується на машинах x86_64 з UEFI, малює робочий стіл у стилі System 7 з Toolbox, написаним з нуля, і запускає власний Finder та програми як процеси в режимі користувача.

> Стан: експериментальний. Система завантажується до робочого стола в QEMU і щонайменше на одній справжній машині, але підтримка обладнання обмежена, а багато частин не завершено.

## Збірка і запуск

Secure Boot має бути вимкнений.

```bash
sudo apt-get install build-essential cmake ninja-build gcc-mingw-w64-x86-64 mtools dosfstools \
    imagemagick perl python3 qemu-system-x86 ovmf
cmake --preset default
cmake --build --preset default
cmake --build --preset default --target qemu
```

Повна документація та подробиці (англійською): [README](../../README.md), [Getting Started](../GETTING_STARTED.md)

Ліцензія: GPL-3.0-or-later. ([LICENSE](../../LICENSE), [NOTICE](../../NOTICE.md))

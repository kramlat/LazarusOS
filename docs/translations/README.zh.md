# LazarusOS

**[English](../../README.md)** | [docs/TRANSLATIONS.md](../TRANSLATIONS.md)

LazarusOS 是经典 Macintosh 操作系统在现代 64 位电脑上的延续。它可在支持 UEFI 的 x86_64 机器上启动，用从零编写的 Toolbox 绘制 System 7 风格的桌面，并将自己的 Finder 和应用程序作为用户态进程运行。

> 状态：实验性。它能在 QEMU 和至少一台真实机器上启动到可用的桌面，但硬件支持有限，许多部分尚未完成。

## 构建与运行

必须关闭 Secure Boot。

```bash
sudo apt-get install build-essential cmake ninja-build gcc-mingw-w64-x86-64 mtools dosfstools \
    imagemagick perl python3 qemu-system-x86 ovmf
cmake --preset default
cmake --build --preset default
cmake --build --preset default --target qemu
```

完整文档与详细内容（英文）： [README](../../README.md), [Getting Started](../GETTING_STARTED.md)

许可证：GPL-3.0-or-later。 ([LICENSE](../../LICENSE), [NOTICE](../../NOTICE.md))

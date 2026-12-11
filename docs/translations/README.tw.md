# LazarusOS

**[English](../../README.md)** | [docs/TRANSLATIONS.md](../TRANSLATIONS.md)

LazarusOS 是經典 Macintosh 作業系統在現代 64 位元電腦上的延續。它可在具備 UEFI 的 x86_64 機器上開機，以從零寫成的 Toolbox 繪製 System 7 風格的桌面，並將自己的 Finder 與應用程式作為使用者模式程序執行。

> 狀態：實驗性。它能在 QEMU 與至少一台真實機器上開機進入可運作的桌面，但硬體支援有限，許多部分尚未完成。

## 建置與執行

必須關閉 Secure Boot。

```bash
sudo apt-get install build-essential cmake ninja-build gcc-mingw-w64-x86-64 mtools dosfstools \
    imagemagick perl python3 qemu-system-x86 ovmf
cmake --preset default
cmake --build --preset default
cmake --build --preset default --target qemu
```

完整文件與詳細內容（英文）： [README](../../README.md), [Getting Started](../GETTING_STARTED.md)

授權：GPL-3.0-or-later。 ([LICENSE](../../LICENSE), [NOTICE](../../NOTICE.md))

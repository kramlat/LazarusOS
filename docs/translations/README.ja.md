# LazarusOS

**[English](../../README.md)** | [docs/TRANSLATIONS.md](../TRANSLATIONS.md)

LazarusOS は、現代の 64 ビット PC 向けに、クラシック Macintosh OS を受け継ぐオペレーティングシステムです。UEFI を備えた x86_64 マシンで起動し、ゼロから書かれた Toolbox で System 7 風のデスクトップを描画し、独自の Finder とアプリケーションをユーザーモードのプロセスとして実行します。

> 状態: 実験段階です。QEMU と少なくとも 1 台の実機で動作するデスクトップまで起動しますが、ハードウェアの対応範囲は狭く、未完成の部分も多くあります。

## ビルドと実行

Secure Boot は無効にしてください。

```bash
sudo apt-get install build-essential cmake ninja-build gcc-mingw-w64-x86-64 mtools dosfstools \
    imagemagick perl python3 qemu-system-x86 ovmf
cmake --preset default
cmake --build --preset default
cmake --build --preset default --target qemu
```

詳細なドキュメント (英語): [README](../../README.md), [Getting Started](../GETTING_STARTED.md)

ライセンス: GPL-3.0-or-later。 ([LICENSE](../../LICENSE), [NOTICE](../../NOTICE.md))

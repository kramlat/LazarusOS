# LazarusOS

**[English](../../README.md)** | [docs/TRANSLATIONS.md](../TRANSLATIONS.md)

LazarusOS는 최신 64비트 PC를 위한 클래식 Macintosh 운영체제의 계승작입니다. UEFI를 갖춘 x86_64 머신에서 부팅하며, 처음부터 새로 작성한 Toolbox로 System 7 스타일의 데스크톱을 그리고, 자체 Finder와 응용 프로그램을 사용자 모드 프로세스로 실행합니다.

> 상태: 실험적입니다. QEMU와 최소 한 대의 실제 기기에서 작동하는 데스크톱까지 부팅되지만, 하드웨어 지원 범위는 좁고 많은 부분이 미완성입니다.

## 빌드 및 실행

Secure Boot는 꺼야 합니다.

```bash
sudo apt-get install build-essential cmake ninja-build gcc-mingw-w64-x86-64 mtools dosfstools \
    imagemagick perl python3 qemu-system-x86 ovmf
cmake --preset default
cmake --build --preset default
cmake --build --preset default --target qemu
```

전체 문서 및 자세한 내용 (영어): [README](../../README.md), [Getting Started](../GETTING_STARTED.md)

라이선스: GPL-3.0-or-later. ([LICENSE](../../LICENSE), [NOTICE](../../NOTICE.md))

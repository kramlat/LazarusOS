# LazarusOS

**[English](../../README.md)** | [docs/TRANSLATIONS.md](../TRANSLATIONS.md)

LazarusOS, modern 64 bit bilgisayarlar için klasik Macintosh işletim sisteminin devamıdır. UEFI'li x86_64 makinelerde açılır, sıfırdan yazılmış bir Toolbox ile System 7 tarzı bir masaüstü çizer ve kendi Finder'ını ve uygulamalarını kullanıcı kipi süreçleri olarak çalıştırır.

> Durum: deneysel. QEMU'da ve en az bir gerçek makinede çalışan bir masaüstüne kadar açılır, ancak donanım desteği sınırlıdır ve birçok bölüm eksiktir.

## Derleme ve çalıştırma

Secure Boot kapalı olmalıdır.

```bash
sudo apt-get install build-essential cmake ninja-build gcc-mingw-w64-x86-64 mtools dosfstools \
    imagemagick perl python3 qemu-system-x86 ovmf
cmake --preset default
cmake --build --preset default
cmake --build --preset default --target qemu
```

Tam belgeler ve ayrıntılar (İngilizce): [README](../../README.md), [Getting Started](../GETTING_STARTED.md)

Lisans: GPL-3.0-or-later. ([LICENSE](../../LICENSE), [NOTICE](../../NOTICE.md))

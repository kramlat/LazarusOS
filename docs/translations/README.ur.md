# LazarusOS

**[English](../../README.md)** | [docs/TRANSLATIONS.md](../TRANSLATIONS.md)

<div dir="rtl">

LazarusOS جدید 64 بٹ کمپیوٹروں کے لیے کلاسک Macintosh آپریٹنگ سسٹم کا تسلسل ہے۔ یہ UEFI والی x86_64 مشینوں پر بوٹ ہوتا ہے، شروع سے لکھے گئے Toolbox کے ساتھ System 7 طرز کا ڈیسک ٹاپ بناتا ہے، اور اپنے Finder اور ایپلیکیشنز کو یوزر موڈ پروسیس کے طور پر چلاتا ہے۔

> حالت: تجرباتی۔ یہ QEMU میں اور کم از کم ایک حقیقی مشین پر کام کرتے ڈیسک ٹاپ تک بوٹ ہوتا ہے، لیکن ہارڈ ویئر کی معاونت محدود ہے اور بہت سے حصے ادھورے ہیں۔

## بنانا اور چلانا

Secure Boot بند ہونا چاہیے۔

```bash
sudo apt-get install build-essential cmake ninja-build gcc-mingw-w64-x86-64 mtools dosfstools \
    imagemagick perl python3 qemu-system-x86 ovmf
cmake --preset default
cmake --build --preset default
cmake --build --preset default --target qemu
```

مکمل دستاویزات اور تفصیلات (انگریزی میں): [README](../../README.md), [Getting Started](../GETTING_STARTED.md)

لائسنس: GPL-3.0-or-later۔ ([LICENSE](../../LICENSE), [NOTICE](../../NOTICE.md))

</div>

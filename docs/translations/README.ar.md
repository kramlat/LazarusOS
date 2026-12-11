# LazarusOS

**[English](../../README.md)** | [docs/TRANSLATIONS.md](../TRANSLATIONS.md)

<div dir="rtl">

LazarusOS استمرار لنظام تشغيل ماكنتوش الكلاسيكي لأجهزة الحاسوب الحديثة ذات 64 بت. يقلع على أجهزة x86_64 مع UEFI، ويرسم سطح مكتب بأسلوب System 7 بصندوق أدوات مكتوب من الصفر، ويشغّل المستكشف (Finder) والتطبيقات الخاصة به كعمليات في وضع المستخدم.

> الحالة: تجريبي. يقلع إلى سطح مكتب يعمل في QEMU وعلى جهاز حقيقي واحد على الأقل، لكن تغطية العتاد محدودة وكثير من الأجزاء غير مكتملة.

## البناء والتشغيل

يجب إيقاف Secure Boot.

```bash
sudo apt-get install build-essential cmake ninja-build gcc-mingw-w64-x86-64 mtools dosfstools \
    imagemagick perl python3 qemu-system-x86 ovmf
cmake --preset default
cmake --build --preset default
cmake --build --preset default --target qemu
```

التفاصيل والوثائق الكاملة (بالإنجليزية): [README](../../README.md), [Getting Started](../GETTING_STARTED.md)

الترخيص: GPL-3.0-or-later. ([LICENSE](../../LICENSE), [NOTICE](../../NOTICE.md))

</div>

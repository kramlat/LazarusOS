# LazarusOS

**[English](../../README.md)** | [docs/TRANSLATIONS.md](../TRANSLATIONS.md)

LazarusOS হলো আধুনিক ৬৪-বিট পিসির জন্য ক্লাসিক ম্যাকিনটশ অপারেটিং সিস্টেমের ধারাবাহিকতা। এটি UEFI সহ x86_64 মেশিনে বুট করে, শুরু থেকে লেখা Toolbox দিয়ে System 7-ধাঁচের ডেস্কটপ আঁকে এবং নিজস্ব Finder ও অ্যাপ্লিকেশনগুলোকে ব্যবহারকারী-মোডের প্রসেস হিসেবে চালায়।

> অবস্থা: পরীক্ষামূলক। এটি QEMU-তে এবং অন্তত একটি বাস্তব মেশিনে কার্যকর ডেস্কটপ পর্যন্ত বুট করে, কিন্তু হার্ডওয়্যার সমর্থন সীমিত এবং অনেক অংশ অসম্পূর্ণ।

## তৈরি ও চালানো

Secure Boot বন্ধ থাকতে হবে।

```bash
sudo apt-get install build-essential cmake ninja-build gcc-mingw-w64-x86-64 mtools dosfstools \
    imagemagick perl python3 qemu-system-x86 ovmf
cmake --preset default
cmake --build --preset default
cmake --build --preset default --target qemu
```

সম্পূর্ণ ডকুমেন্টেশন ও বিস্তারিত (ইংরেজিতে): [README](../../README.md), [Getting Started](../GETTING_STARTED.md)

লাইসেন্স: GPL-3.0-or-later। ([LICENSE](../../LICENSE), [NOTICE](../../NOTICE.md))

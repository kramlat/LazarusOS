# LazarusOS

**[English](../../README.md)** | [docs/TRANSLATIONS.md](../TRANSLATIONS.md)

LazarusOS आधुनिक 64-बिट पीसी के लिए क्लासिक Macintosh ऑपरेटिंग सिस्टम की निरंतरता है। यह UEFI वाली x86_64 मशीनों पर बूट होता है, शुरू से लिखे Toolbox के साथ System 7 शैली का डेस्कटॉप बनाता है, और अपने Finder तथा एप्लिकेशन को यूज़र-मोड प्रोसेस के रूप में चलाता है।

> स्थिति: प्रायोगिक। यह QEMU में और कम से कम एक असली मशीन पर चालू डेस्कटॉप तक बूट होता है, लेकिन हार्डवेयर समर्थन सीमित है और कई हिस्से अधूरे हैं।

## बनाना और चलाना

Secure Boot बंद होना चाहिए।

```bash
sudo apt-get install build-essential cmake ninja-build gcc-mingw-w64-x86-64 mtools dosfstools \
    imagemagick perl python3 qemu-system-x86 ovmf
cmake --preset default
cmake --build --preset default
cmake --build --preset default --target qemu
```

पूरा दस्तावेज़ और विवरण (अंग्रेज़ी में): [README](../../README.md), [Getting Started](../GETTING_STARTED.md)

लाइसेंस: GPL-3.0-or-later। ([LICENSE](../../LICENSE), [NOTICE](../../NOTICE.md))

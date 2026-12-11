# LazarusOS

**[English](../../README.md)** | [docs/TRANSLATIONS.md](../TRANSLATIONS.md)

Το LazarusOS είναι συνέχεια του κλασικού λειτουργικού συστήματος Macintosh για σύγχρονους υπολογιστές 64 bit. Εκκινεί σε μηχανήματα x86_64 με UEFI, σχεδιάζει επιφάνεια εργασίας τύπου System 7 με Toolbox γραμμένο από το μηδέν και εκτελεί τον δικό του Finder και τις εφαρμογές του ως διεργασίες σε λειτουργία χρήστη.

> Κατάσταση: πειραματικό. Εκκινεί σε λειτουργική επιφάνεια εργασίας στο QEMU και σε τουλάχιστον ένα πραγματικό μηχάνημα, αλλά η κάλυψη υλικού είναι περιορισμένη και πολλά μέρη είναι ημιτελή.

## Μεταγλώττιση και εκτέλεση

Το Secure Boot πρέπει να είναι απενεργοποιημένο.

```bash
sudo apt-get install build-essential cmake ninja-build gcc-mingw-w64-x86-64 mtools dosfstools \
    imagemagick perl python3 qemu-system-x86 ovmf
cmake --preset default
cmake --build --preset default
cmake --build --preset default --target qemu
```

Πλήρης τεκμηρίωση και λεπτομέρειες (στα αγγλικά): [README](../../README.md), [Getting Started](../GETTING_STARTED.md)

Άδεια χρήσης: GPL-3.0-or-later. ([LICENSE](../../LICENSE), [NOTICE](../../NOTICE.md))

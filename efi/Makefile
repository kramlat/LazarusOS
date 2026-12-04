# LazarusOS EFI loader. Cross-built as a PE32+ EFI application with mingw: its
# native ABI is the Microsoft x64 ABI that UEFI mandates, and no gnu-efi install
# is needed. It lives on the (FAT) EFI System Partition and reads the kernel and the
# Toolbox ROM from the blessed System Folder of the HFS+ Volume partition with the
# shared read-only HFS+ driver (src/FS/hfsplus).
CC      = x86_64-w64-mingw32-gcc
OUT     := bootx86_64.efi
CFLAGS  := -Wall -Wextra -Werror -O2 -ffreestanding -fno-stack-protector -fno-builtin \
           -mno-red-zone -mno-sse -mno-mmx -fshort-wchar -std=gnu2x \
           -idirafter ../include -I../src/FS/hfsplus
LDFLAGS := -nostdlib -Wl,--subsystem,10 -Wl,-e,efi_main -Wl,--image-base,0x400000

all: $(OUT)
$(OUT): bootx86_64.c ../src/FS/hfsplus/hfsplus.c ../src/FS/hfsplus/hp_casefold.inc ../include/FS/hfsplus.h
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ bootx86_64.c
clean:
	rm -f $(OUT)
.PHONY: all clean

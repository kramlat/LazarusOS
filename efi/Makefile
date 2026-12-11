# LazarusOS EFI loader. Cross-built as a PE32+ EFI application with mingw: its
# native ABI is the Microsoft x64 ABI that UEFI mandates, and no gnu-efi install
# is needed. It lives on the (FAT) EFI System Partition and reads the kernel and the
# Toolbox ROM from the blessed System Folder of the HFS+ Volume partition with the
# shared read-only HFS+ driver (src/FS/hfsplus).
CC      = x86_64-w64-mingw32-gcc
OUT     := bootx86_64.efi
CFLAGS  := -Wall -Wextra -Werror -O2 -ffreestanding -fno-stack-protector -fno-builtin \
           -mno-red-zone -mno-sse -mno-mmx -fshort-wchar -std=gnu2x \
           -Ishim -I../src/Platform/x86_64 -idirafter ../include -I../src/FS/hfsplus
LDFLAGS := -nostdlib -Wl,--subsystem,10 -Wl,-e,efi_main -Wl,--image-base,0x400000

all: $(OUT)
PICT ?= ../build/startup_sun.pict
VIRTIO_SRC = virtio_shim.c ../src/Platform/x86_64/virtio_pci.c ../src/Platform/x86_64/virtio_snd.c
$(OUT): bootx86_64.c ../src/SoundManager/boot_chime_data.h pict_blob.S $(VIRTIO_SRC) sadsun.c syserror.c ../include/jollyroger.h $(PICT) ../src/FS/hfsplus/hfsplus.c ../src/FS/hfsplus/hp_casefold.inc ../include/FS/hfsplus.h ../include/BootCard.h ../include/PictLite.h
	$(CC) $(CFLAGS) -DPICT_PATH='"$(PICT)"' $(LDFLAGS) -o $@ bootx86_64.c pict_blob.S $(VIRTIO_SRC)
clean:
	rm -f $(OUT)
.PHONY: all clean

# LazarusOS EFI loader. Cross-built as a PE32+ EFI application with mingw: its
# native ABI is the Microsoft x64 ABI that UEFI mandates, and no gnu-efi install
# is needed. The Toolbox ROM (built by the top-level Makefile with the kernel's
# own toolchain) is embedded as a flat blob, so the .efi is one self-contained file.
CC      = x86_64-w64-mingw32-gcc
OUT     := bootx86_64.efi
ROM     ?= ../build/toolbox.rom
CFLAGS  := -Wall -Wextra -Werror -O2 -ffreestanding -fno-stack-protector -fno-builtin \
           -mno-red-zone -mno-sse -mno-mmx -fshort-wchar -std=gnu2x
LDFLAGS := -nostdlib -Wl,--subsystem,10 -Wl,-e,efi_main -Wl,--image-base,0x400000

all: $(OUT)
$(OUT): bootx86_64.c rom_blob.S $(ROM)
	$(CC) $(CFLAGS) -DROM_PATH='"$(ROM)"' $(LDFLAGS) -o $@ bootx86_64.c rom_blob.S
clean:
	rm -f $(OUT)
.PHONY: all clean

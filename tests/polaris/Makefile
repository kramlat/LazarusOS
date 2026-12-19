# Host test for the ATOM interpreter: runs the Polaris driver's display tables from a real video BIOS against fake registers.
#   make -C tests/polaris test ROM=/path/to/polaris.rom
# The ROM is not in the tree: dump the card's own (Linux: /sys/kernel/debug/dri/N/amdgpu_vbios) or use a published RX 470-590 image.
CC ?= gcc
CFLAGS = -std=gnu2x -O1 -g -Wall -Wextra -Wshadow -Wcast-qual -Wswitch-default -fsanitize=address,undefined
SRC = ../../src/Platform/x86_64/atom.c
atom_test: atom_test.c $(SRC) ../../src/Platform/x86_64/atom.h
	$(CC) $(CFLAGS) -o $@ atom_test.c $(SRC)
test: atom_test
	./atom_test "$(ROM)"

# Host test for the image decoders: decodes files and compares with ImageMagick's output.
#   make -C tests/image test
CC ?= gcc
CFLAGS = -std=gnu2x -O1 -g -Wall -Wextra -Wshadow -fsanitize=address,undefined -idirafter ../../include
SRC = ../../src/Image/Wallpaper.c ../../src/Image/ImageMem.c ../../src/Image/ImageDecode.c ../../src/Image/Inflate.c ../../src/Image/PngDecode.c ../../src/Image/BmpDecode.c ../../src/Image/GifDecode.c ../../src/Image/JpegDecode.c
decode_test: decode_test.c $(SRC)
	$(CC) $(CFLAGS) -DUSE_ARENA -o $@ decode_test.c $(SRC)
decode_test_host: decode_test.c $(SRC)
	$(CC) $(CFLAGS) -DIMAGE_HOST -o $@ decode_test.c $(SRC)
test: decode_test
	./run.sh
wp_test: wp_test.c $(SRC)
	$(CC) $(CFLAGS) -DUSE_ARENA -o $@ wp_test.c $(SRC)

# Host test for the image decoders: decodes files and compares with ImageMagick's output.
#   make -C tests/image test
CC ?= gcc
CFLAGS = -std=gnu2x -O1 -g -Wall -Wextra -Wshadow -fsanitize=address,undefined -idirafter ../../include
SRC = ../../src/Image/ImageDecode.c ../../src/Image/Inflate.c ../../src/Image/PngDecode.c ../../src/Image/BmpDecode.c ../../src/Image/GifDecode.c ../../src/Image/JpegDecode.c
decode_test: decode_test.c $(SRC)
	$(CC) $(CFLAGS) -o $@ decode_test.c $(SRC)
test: decode_test
	./run.sh

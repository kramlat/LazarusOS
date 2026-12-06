/*
 * ImageDecode.h - LazarusOS's own picture decoders: PNG, JPEG, GIF and BMP into 32-bit pixels
 *
 * Image_Decode looks at the first bytes to tell what a file is (the way GIMP's file plug-ins do with their magic numbers),
 * hands it to the matching decoder and returns the picture as 0xAARRGGBB pixels, row 0 on top. The decoders are written
 * from the formats' specifications; they share nothing with any library. They take any size of input, check every length
 * they read, and fail (returning false) instead of running past a buffer; a damaged file is an error, never a crash.
 * Memory comes from malloc/free, so the same sources build in the kernel and in the host test (tests/image).
 */
#ifndef IMAGE_DECODE_H
#define IMAGE_DECODE_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

typedef struct ImageRGBA {
    int       w, h;
    uint32_t* px;                       /* w * h pixels, 0xAARRGGBB, not premultiplied */
} ImageRGBA;

typedef enum { IMG_UNKNOWN = 0, IMG_PNG, IMG_JPEG, IMG_GIF, IMG_BMP } ImageFormat;

/* a picture this big or bigger is refused (it would not fit anywhere sensible) */
#define IMAGE_MAX_DIM 16384
#define IMAGE_MAX_PIXELS (64u * 1024u * 1024u)

ImageFormat Image_Sniff(const uint8_t* data, size_t size);
bool        Image_Decode(const uint8_t* data, size_t size, ImageRGBA* out);   /* true: out owns out->px */
void        Image_Free(ImageRGBA* img);

/* the individual decoders (Image_Decode calls them); each returns false on any error and leaves *out empty */
bool Png_Decode(const uint8_t* data, size_t size, ImageRGBA* out);
bool Bmp_Decode(const uint8_t* data, size_t size, ImageRGBA* out);
bool Gif_Decode(const uint8_t* data, size_t size, ImageRGBA* out);
bool Jpeg_Decode(const uint8_t* data, size_t size, ImageRGBA* out);

/* inflate (zlib's format without the checks): data is the deflate stream itself; the output must come to exactly outCap bytes
 * or fewer. Returns the number of bytes written, or -1 on a damaged stream. */
long Inflate_Raw(const uint8_t* in, size_t inLen, uint8_t* out, size_t outCap);

/* allocate an image of w x h (cleared to 0); false if the size is unreasonable or memory is short */
bool Image_Alloc(ImageRGBA* img, int w, int h);

#endif

/* ImageDecode.c - format detection and the shared allocation; see include/Image/ImageDecode.h */
#include "Image/ImageDecode.h"
#include "Image/ImageMem.h"
#include <string.h>

ImageFormat Image_Sniff(const uint8_t* d, size_t n) {
    if (n >= 8 && d[0] == 0x89 && d[1] == 'P' && d[2] == 'N' && d[3] == 'G' && d[4] == 0x0D && d[5] == 0x0A && d[6] == 0x1A && d[7] == 0x0A) return IMG_PNG;
    if (n >= 3 && d[0] == 0xFF && d[1] == 0xD8 && d[2] == 0xFF) return IMG_JPEG;
    if (n >= 6 && d[0] == 'G' && d[1] == 'I' && d[2] == 'F' && d[3] == '8' && (d[4] == '7' || d[4] == '9') && d[5] == 'a') return IMG_GIF;
    if (n >= 2 && d[0] == 'B' && d[1] == 'M') return IMG_BMP;
    return IMG_UNKNOWN;
}

bool Image_Alloc(ImageRGBA* img, int w, int h) {
    img->w = img->h = 0; img->px = NULL;
    if (w <= 0 || h <= 0 || w > IMAGE_MAX_DIM || h > IMAGE_MAX_DIM || (uint64_t)w * (uint64_t)h > IMAGE_MAX_PIXELS) return false;
    img->px = (uint32_t*)Img_Calloc((size_t)w * (size_t)h, 4);
    if (!img->px) return false;
    img->w = w; img->h = h;
    return true;
}

void Image_Free(ImageRGBA* img) {
    if (img && img->px) Img_Free(img->px);
    if (img) { img->px = NULL; img->w = img->h = 0; }
}

bool Image_Decode(const uint8_t* data, size_t size, ImageRGBA* out) {
    out->w = out->h = 0; out->px = NULL;
    switch (Image_Sniff(data, size)) {
        case IMG_PNG:  return Png_Decode(data, size, out);
        case IMG_JPEG: return Jpeg_Decode(data, size, out);
        case IMG_GIF:  return Gif_Decode(data, size, out);
        case IMG_BMP:  return Bmp_Decode(data, size, out);
        default:       return false;
    }
}

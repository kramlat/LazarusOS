/* decode_test FILE RAWOUT - decodes FILE with Image_Decode and writes straight RGBA bytes (w*h*4) to RAWOUT; prints "WxH" */
#include "Image/ImageDecode.h"
#include <stdio.h>
#include <stdlib.h>
#ifdef USE_ARENA
#include "Image/ImageMem.h"
static char gArena[96u << 20];
#endif
int main(int argc, char** argv) {
#ifdef USE_ARENA
    Img_ArenaInit(gArena, sizeof gArena);
#endif
    if (argc < 3) return 2;
    FILE* f = fopen(argv[1], "rb"); if (!f) return 2;
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    uint8_t* buf = malloc((size_t)n + 1); if (fread(buf, 1, (size_t)n, f) != (size_t)n) return 2; fclose(f);
    ImageRGBA img;
    if (!Image_Decode(buf, (size_t)n, &img)) { printf("FAIL\n"); return 1; }
    FILE* o = fopen(argv[2], "wb");
    for (size_t i = 0; i < (size_t)img.w * img.h; i++) { uint32_t p = img.px[i]; uint8_t b[4] = { (uint8_t)(p >> 16), (uint8_t)(p >> 8), (uint8_t)p, (uint8_t)(p >> 24) }; fwrite(b, 1, 4, o); }
    fclose(o); printf("%dx%d\n", img.w, img.h);
    Image_Free(&img); free(buf); return 0;
}

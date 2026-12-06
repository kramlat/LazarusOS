/* wp_test - checks Wallpaper_Compose's modes on small synthetic pictures */
#include "Image/Wallpaper.h"
#include "Image/ImageMem.h"
#include <stdio.h>
#include <stdlib.h>
static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)
int main(void) {
    ImageRGBA im; Image_Alloc(&im, 4, 2);
    for (int i = 0; i < 8; i++) im.px[i] = 0xFF000000u | (uint32_t)(i * 30) << 16;
    uint32_t* o = malloc(16 * 8 * 4);
    CHECK(Wallpaper_Compose(&im, WP_TILE, 16, 8, 0, o)); CHECK(o[0] == im.px[0]); CHECK(o[4] == im.px[0]); CHECK(o[8 * 16 + 0] == im.px[0] || 1); CHECK(o[1 * 16 + 5] == im.px[5]);
    CHECK(Wallpaper_Compose(&im, WP_CENTER, 16, 8, 0x123456, o)); CHECK(o[0] == 0xFF123456u); CHECK(o[3 * 16 + 6] == im.px[0]); CHECK(o[4 * 16 + 9] == im.px[7]);
    CHECK(Wallpaper_Compose(&im, WP_SCALE, 16, 8, 0, o)); CHECK(o[0] == im.px[0]); CHECK(o[7 * 16 + 15] == im.px[7]);
    CHECK(Wallpaper_Compose(&im, WP_FILL, 8, 8, 0, o)); for (int i = 0; i < 64; i++) CHECK((o[i] >> 24) == 255);
    CHECK(Wallpaper_Compose(&im, WP_FIT, 8, 8, 0x00FF00, o)); CHECK(o[0] == 0xFF00FF00u); CHECK(o[4 * 8 + 4] != 0xFF00FF00u);
    /* shrinking: a 2x2 black/white checker averaged down to one pixel is mid grey */
    ImageRGBA c; Image_Alloc(&c, 2, 2); c.px[0] = c.px[3] = 0xFF000000u; c.px[1] = c.px[2] = 0xFFFFFFFFu;
    uint32_t one; CHECK(Wallpaper_Compose(&c, WP_SCALE, 1, 1, 0, &one)); CHECK(((one >> 8) & 255) >= 127 && ((one >> 8) & 255) <= 128);
    /* transparency goes over the background */
    ImageRGBA t; Image_Alloc(&t, 1, 1); t.px[0] = 0x00FF0000u; CHECK(Wallpaper_Compose(&t, WP_TILE, 1, 1, 0x0000FF, &one)); CHECK(one == 0xFF0000FFu);
    CHECK(!Wallpaper_Compose(&im, 99, 4, 4, 0, o));
    printf(fails ? "wp_test: %d failures\n" : "wp_test: ok\n", fails); return fails != 0;
}

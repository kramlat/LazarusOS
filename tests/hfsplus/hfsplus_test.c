/* Host test for the HFS+ reader: hfsplus_test IMAGE [path-to-cat]. Builds with: cc -I include -I src/FS/hfsplus */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "FS/hfsplus.h"

static int rd(void* ctx, uint64_t off, void* buf, uint32_t len) {
    FILE* f = ctx;
    if (fseek(f, (long)off, SEEK_SET) != 0) return -1;
    return fread(buf, 1, len, f) == len ? 0 : -1;
}
static void show(const HPEntry* e, int depth) {
    printf("%*s%s%s id=%u", depth * 2, "", e->name, e->isFolder ? "/" : "", e->id);
    if (e->isFolder) printf(" valence=%u", e->valence);
    else printf(" flags=0x%x type=%.4s creator=%.4s data=%llu rsrc=%llu", (unsigned)(e->finderInfo[2] >> 16),
                (const char[]){ (char)(e->type >> 24), (char)(e->type >> 16), (char)(e->type >> 8), (char)e->type },
                (const char[]){ (char)(e->creator >> 24), (char)(e->creator >> 16), (char)(e->creator >> 8), (char)e->creator },
                (unsigned long long)e->dataFork.logicalSize, (unsigned long long)e->rsrcFork.logicalSize);
    printf("\n");
}
static HPVol vol;
static bool walk(void* user, const HPEntry* e) {
    int depth = *(int*)user;
    show(e, depth);
    if (e->isFolder) { int d = depth + 1; HPEntry copy = *e; HP_Enumerate(&vol, copy.id, walk, &d); }
    return true;
}
int main(int argc, char** argv) {
    FILE* f = fopen(argv[1], "rb");
    if (!f) { perror(argv[1]); return 2; }
    if (!HP_Mount(&vol, rd, f, 0)) { printf("mount failed\n"); return 1; }
    printf("mounted: blockSize=%u blocks=%u hfsx=%d blessed=%u\n", vol.blockSize, vol.totalBlocks, vol.caseSensitive, HP_BlessedFolderID(&vol));
    int d = 1;
    HP_Enumerate(&vol, HP_ROOT_FOLDER, walk, &d);
    if (argc > 2) {
        HPEntry e;
        if (!HP_LookupPath(&vol, argv[2], &e)) { printf("lookup %s failed\n", argv[2]); return 1; }
        show(&e, 0);
        if (!e.isFolder) {
            bool rsrc = argc > 3 && strcmp(argv[3], "rsrc") == 0;      /* read the resource fork instead */
            uint64_t want = rsrc ? e.rsrcFork.logicalSize : e.dataFork.logicalSize;
            char* buf = malloc(want + 1);
            int64_t n = HP_ReadFork(&vol, &e, rsrc, 0, buf, want);
            printf("read %lld bytes\n", (long long)n);
            if (n > 0) fwrite(buf, 1, (size_t)n, stdout);
            printf("\n");
        }
    }
    return 0;
}

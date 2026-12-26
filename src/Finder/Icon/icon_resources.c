/* Icon Resource Loading
 * Handles ICN#, cicn, BNDL/FREF lookups
 */

#include "Finder/Icon/icon_resources.h"
#include <string.h>
#include <stddef.h>
#include <stdlib.h>
#include "Resources/icons_generated.h"
#include "Finder/Icon/icon_standins.h"
#include "Finder/Icon/icon_system.h"
#include "ResourceManager.h"
#include "SystemTypes.h"
#include "MemoryMgr/MemoryManager.h"
#include "ResourceMgr/ResourceMgr.h"

/* Resource types */
#define FOUR_CHAR_CODE(x) ((UInt32)(x))
#define kICN_Type  FOUR_CHAR_CODE(FOURCC('I','C','N','#'))
#define kCicn_Type FOUR_CHAR_CODE(FOURCC('c','i','c','n'))

/* Static buffers for icon data (persistent across calls) */
static uint8_t gIconBitmap[128];
static uint8_t gIconMask[128];

/* ---- 'icns': the Icon Services family, 24-bit colour with an 8-bit mask --------------------------------------------------
 * ih32/il32/is32 hold the red, green and blue planes, each run-length packed (a control byte below 0x80 copies n + 1 bytes,
 * 0x80 and up repeats the next byte n - 0x80 + 3 times); h8mk/l8mk/s8mk are the masks; ICN# and ics# the 1-bit versions.
 * The icon port writes pixels without blending, so the mask is cut at half: a pixel is drawn whole or not at all. */
#define ICNS_SLOTS 24
typedef struct IcnsStore {                                           /* an icon family and the pixels it points at */
    IconFamily fam;
    uint32_t large[32 * 32], small[16 * 16];
    uint8_t  limg[128], lmask[128], simg[32], smask[32];
} IcnsStore;
static struct {
    int16_t id;
    bool    ok;                                                      /* a slot is taken once its family has loaded */
    IcnsStore st;
} gIcns[ICNS_SLOTS];

static uint32_t Be32(const uint8_t* p) { return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3]; }

/* Unpack one packed channel of N bytes from [*p, end); false when the data runs out. */
static bool IcnsUnpack(const uint8_t** p, const uint8_t* end, uint8_t* dst, int n) {
    int got = 0;
    while (got < n) {
        if (*p >= end) return false;
        uint8_t c = *(*p)++;
        if (c < 0x80) {
            int len = c + 1;
            if (*p + len > end || got + len > n) return false;
            memcpy(dst + got, *p, (size_t)len);
            *p += len; got += len;
        } else {
            int len = c - 0x80 + 3;
            if (*p >= end || got + len > n) return false;
            memset(dst + got, **p, (size_t)len);
            (*p)++; got += len;
        }
    }
    return true;
}

/* Colour pixels (ARGB) of one size from its packed planes and its mask. */
static bool IcnsColour(const uint8_t* rgb, const uint8_t* rgbEnd, const uint8_t* mask, int n, uint32_t* dst) {
    uint8_t plane[3][32 * 32];
    const uint8_t* p = rgb;
    for (int c = 0; c < 3; c++) if (!IcnsUnpack(&p, rgbEnd, plane[c], n * n)) return false;
    for (int i = 0; i < n * n; i++) {
        uint32_t a = mask[i] >= 128 ? 0xFFu : 0;
        dst[i] = a ? ((a << 24) | ((uint32_t)plane[0][i] << 16) | ((uint32_t)plane[1][i] << 8) | plane[2][i]) : 0;
    }
    return true;
}

/* An 'icns' resource's bytes as an icon family in `st` (32x32 needed, 16x16 when it has one); NULL when it will not do. */
static const IconFamily* IcnsBuild(const uint8_t* d, SInt32 size, IcnsStore* st) {
    if (!d || size < 8 || Be32(d) != FOURCC('i','c','n','s') || Be32(d + 4) > (uint32_t)size) return NULL;

    const uint8_t *il32 = NULL, *l8mk = NULL, *is32 = NULL, *s8mk = NULL, *icn = NULL, *ics = NULL;
    uint32_t il32Len = 0, is32Len = 0;
    for (uint32_t o = 8; o + 8 <= Be32(d + 4);) {
        uint32_t type = Be32(d + o), len = Be32(d + o + 4);
        if (len < 8 || o + len > Be32(d + 4)) break;
        const uint8_t* body = d + o + 8;
        uint32_t blen = len - 8;
        if (type == FOURCC('i','l','3','2'))      { il32 = body; il32Len = blen; }
        else if (type == FOURCC('l','8','m','k') && blen == 1024) l8mk = body;
        else if (type == FOURCC('i','s','3','2')) { is32 = body; is32Len = blen; }
        else if (type == FOURCC('s','8','m','k') && blen == 256)  s8mk = body;
        else if (type == FOURCC('I','C','N','#') && blen == 256)  icn = body;
        else if (type == FOURCC('i','c','s','#') && blen == 64)   ics = body;
        o += len;
    }
    if (!il32 || !l8mk || !IcnsColour(il32, il32 + il32Len, l8mk, 32, st->large)) return NULL;

    IconFamily* f = &st->fam;
    memset(f, 0, sizeof *f);
    f->large.w = 32; f->large.h = 32; f->large.depth = kIconColor32;
    f->large.argb32 = st->large;
    if (icn) {
        memcpy(st->limg, icn, 128);
        memcpy(st->lmask, icn + 128, 128);
        f->large.img1b = st->limg;
        f->large.mask1b = st->lmask;
    }
    if (is32 && s8mk && IcnsColour(is32, is32 + is32Len, s8mk, 16, st->small)) {
        f->small.w = 16; f->small.h = 16; f->small.depth = kIconColor32;
        f->small.argb32 = st->small;
        if (ics) {
            memcpy(st->simg, ics, 32);
            memcpy(st->smask, ics + 32, 32);
            f->small.img1b = st->simg;
            f->small.mask1b = st->smask;
        }
        f->hasSmall = true;
    }
    return f;
}

/* The 'icns' resource of an icon ID as an icon family; the family lives in the cache. */
static const IconFamily* IcnsFamily(int16_t id) {
    int freeSlot = -1;
    for (int i = 0; i < ICNS_SLOTS; i++) {
        if (gIcns[i].ok && gIcns[i].id == id) return &gIcns[i].st.fam;
        if (!gIcns[i].ok && freeSlot < 0) freeSlot = i;
    }
    if (freeSlot < 0) return NULL;                                   /* more icons than slots: the other sources serve it */

    Handle h = GetResource(FOURCC('i','c','n','s'), id);              /* kept loaded: fetching the same resource twice fails */
    if (!h) return NULL;
    LoadResource(h);
    const IconFamily* f = IcnsBuild((const uint8_t*)*h, GetHandleSize(h), &gIcns[freeSlot].st);
    if (!f) return NULL;
    gIcns[freeSlot].id = id;
    gIcns[freeSlot].ok = true;
    return f;
}

/* An 'icns' resource read from a file's own fork (the desktop database): a family whose pixels stay allocated for good. */
bool IconRes_FamilyFromIcns(const uint8_t* data, uint32_t size, IconFamily* out) {
    IcnsStore* st = (IcnsStore*)NewPtrClear(sizeof *st);
    if (!st) return false;
    if (!IcnsBuild(data, (SInt32)size, st)) { DisposePtr((Ptr)st); return false; }
    *out = st->fam;
    return true;
}

/* Load icon family by resource ID */
bool IconRes_LoadFamilyByID(int16_t rsrcID, IconFamily* out) {
    const IconFamily* c = IcnsFamily(rsrcID);                     /* the System file's 24-bit family comes first */
    if (c) { *out = *c; return true; }
    const IconFamily* own = IconSys_ArtByID(rsrcID);              /* art drawn for LazarusOS wins over every stand-in */
    if (own) { *out = *own; return true; }

    /* First check generated icon table (imported resources) */
    if (IconGen_FindByID(rsrcID, out)) {
        return true;
    }

    /* Try to load from resource fork files */
    /* First try cicn (color icon) - preferred */
    Handle cicnHandle = GetResource(kCicn_Type, rsrcID);
    if (cicnHandle != NULL) {
        /* cicn format is complex (PixMap + ColorTable + pixel data)
         * For now, fall through to ICN# until cicn parser is implemented */
        ReleaseResource(cicnHandle);
    }

    /* Try ICN# (1-bit icon with mask) */
    Handle icnHandle = GetResource(kICN_Type, rsrcID);
    if (icnHandle == NULL) {
        /* The imported table is keyed by magnitude (-3999 is stored as 3999) */
        if (rsrcID < 0 && IconGen_FindByID((int16_t)-rsrcID, out) && out->large.w) {
            return true;    /* only if it has a large icon; small-only ones fall to the stand-in */
        }
        /* Temporary stand-ins for IDs with no imported art yet */
        return IconStandIn_Find(rsrcID, out);
    }

    /* Load the resource data into memory */
    LoadResource(icnHandle);

    /* Get resource size - should be 256 bytes (128 image + 128 mask) */
    SInt32 size = GetHandleSize(icnHandle);
    if (size != 256) {
        ReleaseResource(icnHandle);
        return false;
    }

    /* Lock the handle and get pointer to data */
    UInt8 state = HGetState(icnHandle);
    HLock(icnHandle);
    uint8_t* data = (uint8_t*)*icnHandle;

    /* Copy icon bitmap (first 128 bytes) */
    memcpy(gIconBitmap, data, 128);

    /* Copy icon mask (next 128 bytes) */
    memcpy(gIconMask, data + 128, 128);

    /* Restore handle state and release */
    HSetState(icnHandle, state);
    ReleaseResource(icnHandle);

    /* Fill IconFamily structure */
    memset(out, 0, sizeof(IconFamily));
    out->large.w = 32;
    out->large.h = 32;
    out->large.depth = kIconDepth1;
    out->large.img1b = gIconBitmap;
    out->large.mask1b = gIconMask;
    out->large.argb32 = NULL;
    out->hasSmall = false;

    return true;
}

/* Map type/creator to icon resource ID */
bool IconRes_MapTypeCreatorToIcon(uint32_t type, uint32_t creator, int16_t* outRsrcID) {
    /* Simple hardcoded mappings for now */

    /* Finder application */
    if (creator == FOURCC('M','A','C','S') || type == FOURCC('F','N','D','R')) {
        *outRsrcID = 999; /* Finder application icon (custom icon from finder.png) */
        return true;
    }

    /* Application */
    if (type == FOURCC('A','P','P','L')) {
        *outRsrcID = -3996;  /* the generic application: the System fmap's APPL icon */
        return true;
    }

    /* TeachText document */
    if (type == FOURCC('T','E','X','T') && creator == FOURCC('t','t','x','t')) {
        *outRsrcID = 129;  /* TeachText document */
        return true;
    }

    /* SimpleText document */
    if (type == FOURCC('T','E','X','T') && creator == FOURCC('s','t','x','t')) {
        *outRsrcID = 130;
        return true;
    }

    /* Generic text file */
    if (type == FOURCC('T','E','X','T')) {
        *outRsrcID = 131;
        return true;
    }

    return false;
}

/* Load custom icon from path */
bool IconRes_LoadCustomIconForPath(const char* path, IconFamily* out) {
    if (!path || !out) {
        return false;
    }

    /* Check for Icon\r file in folder */
    /* Icon\r is a special file with 0x0D (carriage return) as last char of name */
    char iconPath[1024];
    size_t pathLen = strlen(path);

    if (pathLen + 7 > sizeof(iconPath)) {  /* 7 = "/Icon" + '\r' + '\0' */
        return false;
    }

    /* Build path to Icon\r file */
    strncpy(iconPath, path, sizeof(iconPath) - 1);
    iconPath[sizeof(iconPath) - 1] = '\0';
    {
        size_t len = strlen(iconPath);
        if (len > 0 && iconPath[len - 1] != '/') {
            iconPath[len++] = '/';
            iconPath[len] = '\0';
        }
        /* Append "Icon\r" */
        if (len + 5 < sizeof(iconPath)) {
            memcpy(&iconPath[len], "Icon\r", 5);
            iconPath[len + 5] = '\0';
        }
    }

    /* Try to open the Icon\r file's resource fork */
    /* Convert to unsigned char* for OpenResFile */
    unsigned char pIconPath[256];
    size_t iconPathLen = strlen(iconPath);
    if (iconPathLen > 255) {
        return false;
    }
    pIconPath[0] = (unsigned char)iconPathLen;
    memcpy(&pIconPath[1], iconPath, iconPathLen);

    /* Open resource fork of Icon\r file */
    SInt16 refNum = OpenResFile(pIconPath);
    if (refNum == -1) {
        /* No Icon\r file found */
        return false;
    }

    /* Try to load ICN# resource ID 128 (standard custom icon ID) */
    UseResFile(refNum);
    Handle icnHandle = Get1Resource(kICN_Type, 128);

    if (icnHandle != NULL) {
        /* Load and parse ICN# resource */
        LoadResource(icnHandle);
        SInt32 size = GetHandleSize(icnHandle);

        if (size == 256) {
            UInt8 state = HGetState(icnHandle);
            HLock(icnHandle);
            uint8_t* data = (uint8_t*)*icnHandle;

            /* Copy icon bitmap (first 128 bytes) */
            memcpy(gIconBitmap, data, 128);

            /* Copy icon mask (next 128 bytes) */
            memcpy(gIconMask, data + 128, 128);

            HSetState(icnHandle, state);
            ReleaseResource(icnHandle);

            /* Fill IconFamily structure */
            memset(out, 0, sizeof(IconFamily));
            out->large.w = 32;
            out->large.h = 32;
            out->large.depth = kIconDepth1;
            out->large.img1b = gIconBitmap;
            out->large.mask1b = gIconMask;
            out->large.argb32 = NULL;
            out->hasSmall = false;

            CloseResFile(refNum);
            return true;
        }

        ReleaseResource(icnHandle);
    }

    CloseResFile(refNum);

    /* HFS+ extended attributes not supported yet */
    return false;
}


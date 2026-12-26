/* Icon Resolution with Priority System
 * Faithful to System 7 icon lookup order
 */

#include "FolderManager/FolderManager.h"
#include "Finder/Icon/icon_types.h"
#include "Finder/Icon/icon_resources.h"
#include "Finder/Icon/icon_system.h"
#include "Finder/desktop_db.h"
#include "Finder/finder.h"
#include "Finder/clipping.h"
#include "FS/vfs.h"
#include <stddef.h>
#include <string.h>
#include "System71StdLib.h"

/* Icon cache for performance */
#define ICON_CACHE_SIZE 32

typedef struct IconCacheEntry {
    uint32_t type;
    uint32_t creator;
    int16_t rsrcID;
    IconFamily family;
    bool valid;
    uint32_t lastAccess;  /* For LRU eviction */
} IconCacheEntry;

static IconCacheEntry gIconCache[ICON_CACHE_SIZE];
static uint32_t gCacheAccessCounter = 0;
static bool gIconSystemInitialized = false;

/* System icon resource IDs (standard System 7 icon IDs) */
#define ICON_ID_GENERIC_FOLDER    128
#define ICON_ID_GENERIC_DOCUMENT  129
#define ICON_ID_GENERIC_APP       130
#define ICON_ID_SYSTEM_FOLDER     131
#define ICON_ID_TRASH_EMPTY       132
#define ICON_ID_TRASH_FULL        133
#define ICON_ID_HARD_DISK         134

/* Initialize icon system */
bool Icon_Init(void) {
    if (gIconSystemInitialized) {
        return true;  /* Already initialized */
    }

    /* Clear icon cache */
    memset(gIconCache, 0, sizeof(gIconCache));
    gCacheAccessCounter = 0;

    /* Pre-load common system icons from resources if available */
    /* This improves performance by caching frequently used icons */

    /* Try to load generic folder icon */
    IconFamily tempFamily;
    if (IconRes_LoadFamilyByID(ICON_ID_GENERIC_FOLDER, &tempFamily)) {
        /* Cache the folder icon for quick access */
        gIconCache[0].type = FOURCC('f','o','l','d');
        gIconCache[0].creator = 0;
        gIconCache[0].rsrcID = ICON_ID_GENERIC_FOLDER;
        gIconCache[0].family = tempFamily;
        gIconCache[0].valid = true;
        gIconCache[0].lastAccess = ++gCacheAccessCounter;
    }

    /* Try to load generic document icon */
    if (IconRes_LoadFamilyByID(ICON_ID_GENERIC_DOCUMENT, &tempFamily)) {
        gIconCache[1].type = FOURCC('T','E','X','T');
        gIconCache[1].creator = 0;
        gIconCache[1].rsrcID = ICON_ID_GENERIC_DOCUMENT;
        gIconCache[1].family = tempFamily;
        gIconCache[1].valid = true;
        gIconCache[1].lastAccess = ++gCacheAccessCounter;
    }

    /* Try to load generic application icon */
    if (IconRes_LoadFamilyByID(ICON_ID_GENERIC_APP, &tempFamily)) {
        gIconCache[2].type = FOURCC('A','P','P','L');
        gIconCache[2].creator = 0;
        gIconCache[2].rsrcID = ICON_ID_GENERIC_APP;
        gIconCache[2].family = tempFamily;
        gIconCache[2].valid = true;
        gIconCache[2].lastAccess = ++gCacheAccessCounter;
    }

    /* Try to load trash icons */
    if (IconRes_LoadFamilyByID(ICON_ID_TRASH_EMPTY, &tempFamily)) {
        gIconCache[3].type = FOURCC('t','r','s','h');
        gIconCache[3].creator = FOURCC('e','m','t','y');
        gIconCache[3].rsrcID = ICON_ID_TRASH_EMPTY;
        gIconCache[3].family = tempFamily;
        gIconCache[3].valid = true;
        gIconCache[3].lastAccess = ++gCacheAccessCounter;
    }

    if (IconRes_LoadFamilyByID(ICON_ID_TRASH_FULL, &tempFamily)) {
        gIconCache[4].type = FOURCC('t','r','s','h');
        gIconCache[4].creator = FOURCC('f','u','l','l');
        gIconCache[4].rsrcID = ICON_ID_TRASH_FULL;
        gIconCache[4].family = tempFamily;
        gIconCache[4].valid = true;
        gIconCache[4].lastAccess = ++gCacheAccessCounter;
    }

    gIconSystemInitialized = true;
    return true;
}

/* Look up icon in cache */
static IconCacheEntry* Icon_FindInCache(uint32_t type, uint32_t creator, int16_t rsrcID) {
    for (int i = 0; i < ICON_CACHE_SIZE; i++) {
        if (gIconCache[i].valid &&
            gIconCache[i].type == type &&
            gIconCache[i].creator == creator &&
            gIconCache[i].rsrcID == rsrcID) {
            gIconCache[i].lastAccess = ++gCacheAccessCounter;
            return &gIconCache[i];
        }
    }
    return NULL;
}

/* Add icon to cache (LRU eviction) */
static IconCacheEntry* Icon_AddToCache(uint32_t type, uint32_t creator, int16_t rsrcID, const IconFamily* family) {
    IconCacheEntry* entry = NULL;

    /* Find empty slot */
    for (int i = 0; i < ICON_CACHE_SIZE; i++) {
        if (!gIconCache[i].valid) {
            entry = &gIconCache[i];
            break;
        }
    }

    /* If no empty slot, evict LRU entry */
    if (!entry) {
        uint32_t minAccess = gCacheAccessCounter;
        int lruIndex = 0;

        for (int i = 0; i < ICON_CACHE_SIZE; i++) {
            if (gIconCache[i].lastAccess < minAccess) {
                minAccess = gIconCache[i].lastAccess;
                lruIndex = i;
            }
        }

        entry = &gIconCache[lruIndex];
    }

    /* Fill cache entry */
    entry->type = type;
    entry->creator = creator;
    entry->rsrcID = rsrcID;
    entry->family = *family;
    entry->valid = true;
    entry->lastAccess = ++gCacheAccessCounter;

    return entry;
}

/* An icon of the System file by its resource ID (a folder type's 'ufd#' descriptor names one, and so does the 'fmap' of the
 * clippings), kept in storage of its own: the loader hands back pointers into one shared buffer, so a second icon would
 * otherwise overwrite the first. */
#define UFD_ICON_SLOTS 12
static struct { int16_t id; bool valid; IconFamily fam; uint8_t img[128], mask[128]; } gUfdIcons[UFD_ICON_SLOTS];

static const IconFamily* Icon_ByID(int16_t id) {
    if (!id) return NULL;
    int freeSlot = -1;
    for (int i = 0; i < UFD_ICON_SLOTS; i++) {
        if (gUfdIcons[i].valid && gUfdIcons[i].id == id) return &gUfdIcons[i].fam;
        if (!gUfdIcons[i].valid && freeSlot < 0) freeSlot = i;
    }
    if (freeSlot < 0) return NULL;                                   /* more distinct icons than slots: use the default */
    IconFamily f;
    if (!IconRes_LoadFamilyByID(id, &f)) return NULL;                /* the artwork is not in the System file (yet) */
    gUfdIcons[freeSlot].fam = f;
    if (f.large.img1b && f.large.mask1b && !f.large.argb32) {         /* a plain ICN#: copy it out of the shared buffer */
        memcpy(gUfdIcons[freeSlot].img, f.large.img1b, 128);
        memcpy(gUfdIcons[freeSlot].mask, f.large.mask1b, 128);
        gUfdIcons[freeSlot].fam.large.img1b = gUfdIcons[freeSlot].img;
        gUfdIcons[freeSlot].fam.large.mask1b = gUfdIcons[freeSlot].mask;
    }
    gUfdIcons[freeSlot].id = id; gUfdIcons[freeSlot].valid = true;
    return &gUfdIcons[freeSlot].fam;
}
static const IconFamily* Icon_FolderTypeIcon(OSType folderType) { return Icon_ByID(FolderMgr_IconIDForType(folderType)); }

/* The Desktop Database: the icon a creator's own bundle gave this file type - the file's own BNDL when the type can carry one, else
 * its application's. A file the database has not seen is registered. */
static bool BundleIcon(const FileKind* fk, const IconFamily** fam) {
    const IconFamily* dtFam = NULL;
    if (fk->isFolder) return false;
    if (DT_CanCarryBundle(fk->type)) {
        if (!DT_Lookup(fk->creator, fk->type, &dtFam) && fk->fileID && DT_Register(fk->vref, fk->fileID, fk->type, fk->creator))
            DT_Lookup(fk->creator, fk->type, &dtFam);
    } else if (fk->type != FOURCC('A','P','P','L')) {                                       /* a document: its application's bundle names the icon */
        if (!(DT_RegisterDocument(fk->type, fk->creator) && DT_Lookup(fk->creator, fk->type, &dtFam))) dtFam = NULL;
    }
    if (!dtFam) return false;
    *fam = dtFam;
    return true;
}

/* Resolve icon for file/folder */
bool Icon_ResolveForNode(const FileKind* fk, IconHandle* out) {
    static IconFamily tempFam;

    if (!fk || !out) return false;

    /* An alias wears its original's icon (a Get Info change of its own would come first, as a custom icon). It is followed once:
     * an alias to an alias keeps the generic alias look, which is also what a broken one gets. */
    if (fk->type == FOURCC('a','l','i','s') && fk->vref && fk->fileID) {
        CatEntry target;
        if (Finder_ResolveAlias((VRefNum)fk->vref, (FileID)fk->fileID, &target) && target.type != FOURCC('a','l','i','s')) {
            FileKind tk = *fk;
            tk.type = target.type; tk.creator = target.creator; tk.fileID = (uint32_t)target.id;
            tk.isFolder = target.kind == kNodeDir; tk.hasCustomIcon = false; tk.path = NULL;
            return Icon_ResolveForNode(&tk, out);
        }
    }

    /* 1) Custom icon (folder/file flag + "Icon\r") */
    if (fk->hasCustomIcon && fk->path) {
        if (IconRes_LoadCustomIconForPath(fk->path, &tempFam)) {
            out->fam = &tempFam;
            out->selected = false;
            return true;
        }
    }

    /*
     * 2) What the node is, before what it claims to contain.
     *
     * This used to come after the type/creator lookup below, which is the
     * wrong way round: a folder's icon follows from its being a folder, not
     * from a type and creator it has no real use for. Every folder here
     * carries creator 'MACS', that lookup maps 'MACS' to the Finder's own
     * icon, and so every folder on screen was drawn as a small Macintosh.
     *
     * A custom icon still wins - it is checked above - which is right: a
     * folder someone has given an icon to should show it.
     */
    if (fk->isTrash) {
        out->fam = fk->isTrashFull ? IconSys_TrashFull() : IconSys_TrashEmpty();
        out->selected = false;
        return true;
    }

    if (fk->isVolume) {
        out->fam = IconSys_DefaultVolume();
        out->selected = false;
        return true;
    }

    if (fk->isFolder) {
        /* A folder's icon follows its type, which the Folder Manager gives it (the System file's 'fld#'/'nfd#') - not its name. */
        OSType ft = (fk->vref && fk->fileID) ? FolderMgr_TypeOf((VRefNum)fk->vref, (DirID)fk->fileID) : 0;
        /* The flags below come from the type when there is one; the caller's record is not touched. */
        Boolean isSys = fk->isSystemFolder, isFonts = fk->isFontsFolder, isExt = fk->isExtensionsFolder;
        Boolean isCtrl = fk->isControlPanelsFolder, isAmnu = fk->isAppleMenuFolder, isHelp = false;
        if (ft) {
            isSys = (ft == FOURCC('m','a','c','s')); isFonts = (ft == FOURCC('f','o','n','t')); isExt = (ft == FOURCC('e','x','t','n'));
            isCtrl = (ft == FOURCC('c','t','r','l')); isAmnu = (ft == FOURCC('a','m','n','u')); isHelp = (ft == FOURCC('f','h','l','p'));
        }
        static const struct { OSType type; int16_t icon; } kOwnArt[] = {   /* nested System Folder folders with art of their own */
            { FOURCC('a','p','p','r'), -3703 }, { FOURCC('a','s','u','p'), -3704 }, { FOURCC('p','r','o','f'), -3706 },
            { FOURCC('c','m','n','u'), -3707 }, { FOURCC('c','d','i','s'), -3708 }, { FOURCC('t','m','p','l'), -3711 },
        };
        for (unsigned i = 0; i < sizeof kOwnArt / sizeof kOwnArt[0]; i++) {
            if (ft != kOwnArt[i].type) continue;
            const IconFamily* nf = Icon_ByID(kOwnArt[i].icon);
            if (nf) { out->fam = nf; out->selected = false; return true; }
        }
        if (ft) {                                   /* a 'ufd#' descriptor (Applications, Documents, the user's own folders) names its icon */
            const IconFamily* uf = Icon_FolderTypeIcon(ft);
            if (uf) { out->fam = uf; out->selected = false; return true; }
        }
        out->fam = isSys  ? IconSys_SystemFolder()
                 : isFonts ? IconSys_FontsFolder()
                 : isExt   ? IconSys_ExtensionsFolder()
                 : isCtrl  ? IconSys_ControlPanelsFolder()
                 : isAmnu  ? IconSys_AppleMenuFolder()
                 : isHelp  ? IconSys_HelpFolder() : IconSys_DefaultFolder();
        out->selected = false;
        return true;
    }

    /* A creator's own bundle beats the icon this system gives the file type by default (the System file's, the Finder's, the shared
     * library books ...): when another creator than the System's claims the type, its BNDL decides. The System's own creator, 'MACS',
     * maps every file to the Finder's icon, so its files keep the defaults below. */
    const IconFamily* dtFamResult = NULL;
    if (fk->creator != FOURCC('M','A','C','S') && fk->creator != 0 && BundleIcon(fk, &dtFamResult)) {
        out->fam = dtFamResult; out->selected = false; return true;
    }

    /* The System file ('zsys') is the suitcase. It has to come before the type and
     * creator lookup, which maps creator 'MACS' to the Finder's icon. */
    if (fk->type == FOURCC('F','N','D','R')) {   /* the Finder */
        out->fam = IconSys_Finder();
        out->selected = false;
        return true;
    }
    if (fk->type == FOURCC('s','h','l','b')) {   /* a shared library: a stack of books */
        const IconFamily* sf = Icon_ByID(-3989);
        if (sf) { out->fam = sf; out->selected = false; return true; }
    }
    if (fk->type == FOURCC('g','b','l','y') || fk->type == FOURCC('G','B','L','Y')) {   /* a patch for the System (a "gibbly"): the System icon with a bandaid */
        const IconFamily* gf = Icon_ByID(-3990);
        if (gf) { out->fam = gf; out->selected = false; return true; }
    }
    if (fk->type == FOURCC('A','P','P','C') && fk->creator == FOURCC('a','p','c','p')) {   /* the Appearance control panel (8.5 and later: 'apcp')  has its own icon */
        out->fam = IconSys_Appearance();
        out->selected = false;
        return true;
    }
    if (!fk->isFolder) {                                   /* a clipping or a desk accessory wears the icon the System file's 'fmap' gives its type */
        const IconFamily* cf = Icon_ByID(Finder_FmapIconID(fk->type));
        if (cf) { out->fam = cf; out->selected = false; return true; }
    }
    if (fk->type == FOURCC('t','b','x','i') && fk->creator == FOURCC('c','h','r','p')) {   /* the Toolbox ROM */
        out->fam = IconSys_ToolboxRom();
        out->selected = false;
        return true;
    }
    /* Monitors & Sound has its own art; every other control panel (cdev, or APPC: an application
     * carrying CDEV resources) wears the one default panel icon whatever its creator, once nothing
     * above (a creator's own BNDL icon) has claimed it. */
    if (fk->type == FOURCC('A','P','P','C') && fk->creator == FOURCC('a','l','a','v')) {
        out->fam = IconSys_MonitorsSound();
        out->selected = false;
        return true;
    }
    if (fk->type == FOURCC('c','d','e','v') || fk->type == FOURCC('A','P','P','C') || fk->creator == FOURCC('c','d','e','v')) {
        out->fam = IconSys_ControlPanel();
        out->selected = false;
        return true;
    }
    if (fk->type == FOURCC('I','N','I','T') && (fk->creator == 0 || fk->creator == FOURCC('\?','\?','\?','\?') || fk->creator == FOURCC('M','A','C','S'))) {   /* an extension with no icon of its own: the puzzle piece */
        out->fam = IconSys_Init();
        out->selected = false;
        return true;
    }
    if (fk->type == FOURCC('L','W','F','N')) {   /* PostScript (LaserWriter) font file */
        out->fam = IconSys_FontLwfn();
        out->selected = false;
        return true;
    }
    if (fk->type == FOURCC('t','f','i','l')) {   /* a font inside a suitcase */
        out->fam = IconSys_FontFile();
        out->selected = false;
        return true;
    }
    if (fk->type == FOURCC('F','F','I','L')) {   /* font suitcase (creator FOURCC('D','M','O','V')) */
        out->fam = IconSys_FontSuitcase();
        out->selected = false;
        return true;
    }
    if (fk->type == FOURCC('z','s','y','s') || fk->type == FOURCC('Z','S','Y','S')) {
        out->fam = IconSys_SystemFile();
        out->selected = false;
        return true;
    }

    /* 2b) The Desktop Database, for the creators the early lookup above left out (the System's own). */
    if (BundleIcon(fk, &dtFamResult)) { out->fam = dtFamResult; out->selected = false; return true; }

    /* 3) Bundles: BNDL/FREF by creator/type. Only files reach this now. */
    int16_t iconID = 0;
    if (IconRes_MapTypeCreatorToIcon(fk->type, fk->creator, &iconID)) {
        /* Check cache first */
        IconCacheEntry* cached = Icon_FindInCache(fk->type, fk->creator, iconID);
        if (cached) {
            out->fam = &cached->family;
            out->selected = false;
            return true;
        }

        /* Not in cache - load from resources */
        if (IconRes_LoadFamilyByID(iconID, &tempFam)) {
            /* Add to cache for future lookups */
            IconCacheEntry* entry = Icon_AddToCache(fk->type, fk->creator, iconID, &tempFam);
            if (entry) {
                out->fam = &entry->family;
            } else {
                out->fam = &tempFam;
            }
            out->selected = false;
            return true;
        }

        /*
         * The table named an icon that is not there.
         *
         * IconRes_MapTypeCreatorToIcon hands back 128 for APPL, 129 and 130
         * for TeachText and SimpleText documents, and 131 for plain text.
         * None of those IDs exist: the extracted icon set is keyed by the
         * resource numbers the icons actually had - all negative, stored here
         * as their absolute values - and the only one of the table's numbers
         * that is present is 999, the Finder's own. So every file fell through
         * to the generic document, which is why an application and a text file
         * look identical.
         *
         * Falling through is the right thing to do; doing it without a word is
         * not. Said once, because the alternative is a line per icon per
         * redraw.
         */

        static bool toldAboutMissingIcon = false;
        if (!toldAboutMissingIcon) {
            toldAboutMissingIcon = true;
            serial_puts("[ICON] type/creator maps to an icon ID that does not exist;\n");
            serial_puts("[ICON] falling back to the generic document for every file.\n");
        }
    }


    /* Default document */
    out->fam = IconSys_DefaultDoc();
    out->selected = false;
    return true;
}

/* Hit testing implementation */
int Icon_HitTest(const IconSlot* slots, int count, int x, int y) {
    for (int i = count - 1; i >= 0; --i) {
        const IconSlot* s = &slots[i];

        /* Check icon bounds */
        if (x >= s->iconR.left && x < s->iconR.right &&
            y >= s->iconR.top && y < s->iconR.bottom) {
            return s->objectId;
        }

        /* Check label bounds */
        if (x >= s->labelR.left && x < s->labelR.right &&
            y >= s->labelR.top && y < s->labelR.bottom) {
            return s->objectId;
        }
    }
    return -1;
}

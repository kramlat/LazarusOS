#include "bootelf.h"
#include "fatkernel.h"
#include "rsrcfork.h"
#include "FS/hfsplus.h"

#define AllocateAnyPages      0
#define AllocateAddr          2
#define LoaderCode            1
#define LoaderData            2
#define EFI_LOAD_ERROR        EFI_ERR(1)
#define PT_LOAD               1
#define SYSV_FAT              0x4C5A4654u      /* 'LZFT': a System whose kernel file is fat */

typedef struct { uint8_t ident[16]; uint16_t type, machine; uint32_t version; uint64_t entry, phoff, shoff;
                 uint32_t flags; uint16_t ehsize, phentsize, phnum, shentsize, shnum, shstrndx; } Elf64_Ehdr;
typedef struct { uint32_t type, flags; uint64_t offset, vaddr, paddr, filesz, memsz, align; } Elf64_Phdr;

static const EFI_GUID GUID_DTB = {0xb1b621d5, 0xf19c, 0x41a5, {0x83,0x0b,0xd9,0x15,0x2c,0x69,0xaa,0xe0}};

/* gcc emits calls to these even when freestanding */
void *memcpy(void *d, const void *s, size_t n);
void *memset(void *d, int c, size_t n);
void *memcpy(void *d, const void *s, size_t n) { uint8_t *a = d; const uint8_t *b = s; while (n--) *a++ = *b++; return d; }
void *memset(void *d, int c, size_t n) { uint8_t *a = d; while (n--) *a++ = (uint8_t)c; return d; }

static EFI_SYSTEM_TABLE *ST;

void lz_init(EFI_SYSTEM_TABLE *st) { ST = st; }

void lz_say(const char *s) {
    CHAR16 buf[128]; size_t n = 0;
    for (;; s++) {
        if (*s == '\n' && n < 126) buf[n++] = '\r';
        if (n >= 126 || !*s) { buf[n] = 0; ST->ConOut->OutputString(ST->ConOut, buf); n = 0; if (!*s) return; }
        buf[n++] = (CHAR16)(uint8_t)*s;
    }
}

void lz_say_hex(uint64_t v) {
    char b[19] = "0x"; int i = 2;
    for (int s = 60; s >= 0; s -= 4) b[i++] = "0123456789abcdef"[(v >> s) & 15];
    b[i] = 0; lz_say(b);
}

EFI_STATUS lz_die(const char *msg, EFI_STATUS st) {
    lz_say("LAZARUS: "); lz_say(msg); lz_say(" ("); lz_say_hex(st); lz_say(")\n");
    return st ? st : EFI_LOAD_ERROR;
}

static int guid_eq(const EFI_GUID *a, const EFI_GUID *b) {
    const uint8_t *x = (const uint8_t *)a, *y = (const uint8_t *)b;
    for (size_t i = 0; i < sizeof *a; i++) if (x[i] != y[i]) return 0;
    return 1;
}

/* ---- the HFS+ volume, read with the shared driver through the firmware's BlockIo ---- */
static HPVol *g_vol;
static uint8_t *g_bounce;
#define BOUNCE_PAGES 64

/* Block-read callback over a UEFI BlockIo handle: any byte offset/length, bounced through aligned blocks. */
static int bio_read(void *ctx, uint64_t off, void *buf, uint32_t len) {
    EFI_BLOCK_IO *b = ctx;
    uint32_t bs = b->Media->BlockSize;
    uint8_t *dst = buf;
    if (bs == 0 || bs > BOUNCE_PAGES * 4096u) return -1;
    while (len) {
        uint64_t lba = off / bs; uint32_t within = (uint32_t)(off % bs);
        uint32_t nblocks = (within + len + bs - 1) / bs, maxb = (BOUNCE_PAGES * 4096u) / bs;
        if (nblocks > maxb) nblocks = maxb;
        if (lba + nblocks > b->Media->LastBlock + 1) return -1;
        if (b->ReadBlocks(b, b->Media->MediaId, lba, (UINTN)nblocks * bs, g_bounce)) return -1;
        uint32_t avail = nblocks * bs - within, n = len < avail ? len : avail;
        memcpy(dst, g_bounce + within, n);
        dst += n; off += n; len -= n;
    }
    return 0;
}

static int find_hfsplus_volume(EFI_BOOT_SERVICES *BS) {
    UINTN count = 0; EFI_HANDLE *handles = 0;
    if (BS->LocateHandleBuffer(2 /*ByProtocol*/, &GUID_BLOCK_IO, 0, &count, &handles) || !handles) return 0;
    for (UINTN i = 0; i < count; i++) {
        EFI_BLOCK_IO *bio;
        if (BS->HandleProtocol(handles[i], &GUID_BLOCK_IO, (void **)&bio) || !bio || !bio->Media || !bio->Media->MediaPresent) continue;
        if (HP_Mount(g_vol, bio_read, bio, 0)) return 1;
    }
    return 0;
}

EFI_STATUS lz_load_kernel(EFI_HANDLE image, EFI_SYSTEM_TABLE *st_, uint16_t elf_machine, LzBoot *b)
{
    EFI_BOOT_SERVICES *BS = st_->BootServices;
    EFI_STATUS st;
    b->image = image; b->st = st_;

    BS->SetWatchdogTimer(0, 0, 0, 0);             /* the firmware resets us after 5 minutes otherwise */

    uint64_t a = 0;
    if ((st = BS->AllocatePages(AllocateAnyPages, LoaderData, BOUNCE_PAGES, &a))) return lz_die("no memory for block reads", st);
    g_bounce = (uint8_t *)a;
    if ((st = BS->AllocatePages(AllocateAnyPages, LoaderData, (sizeof(HPVol) + 0xFFF) >> 12, &a))) return lz_die("no memory for the volume", st);
    g_vol = (HPVol *)a;

    /* 1. The Volume partition and its blessed System Folder. */
    if (!find_hfsplus_volume(BS)) return lz_die("no HFS+ (Mac OS Extended) volume found", 0);
    uint32_t blessed = HP_BlessedFolderID(g_vol);
    if (!blessed) return lz_die("the HFS+ volume has no blessed System Folder", 0);

    /* 2. The System file: a fat System has the sysv tag 'LZFT', and its boot resource names the kernel file. */
    HPEntry se;
    if (!HP_LookupChild(g_vol, blessed, "System", &se) || se.isFolder || !se.rsrcFork.logicalSize) return lz_die("the System Folder has no System file", 0);
    uint64_t sz = se.rsrcFork.logicalSize;
    if ((st = BS->AllocatePages(AllocateAnyPages, LoaderData, (sz + 0xFFF) >> 12, &a))) return lz_die("no memory for the System resource fork", st);
    if (HP_ReadFork(g_vol, &se, true, 0, (void *)a, sz) != (int64_t)sz) return lz_die("cannot read the System resource fork", 0);
    const uint8_t *fork = (const uint8_t *)a;
    uint32_t vl, bl;
    const uint8_t *sv = rf_find(fork, sz, 0x73797376u /* 'sysv' */, 0, &vl);
    if (!sv || vl < 3 || (uint32_t)(3 + sv[2]) + 4 > vl || rf32(sv + 3 + sv[2]) != SYSV_FAT) return lz_die("the System file is not a fat LazarusOS System (sysv tag 'LZFT')", 0);
    const uint8_t *bt = rf_find(fork, sz, 0x626F6F74u /* 'boot' */, 1, &bl);
    if (!bt || bl < 9 || rf16(bt) != 1 || 8u + 1 + bt[8] > bl || bt[8] == 0 || bt[8] >= 63) return lz_die("the System file has no usable boot resource", 0);
    char kernel_name[64];
    memcpy(kernel_name, bt + 9, bt[8]); kernel_name[bt[8]] = 0;

    /* 3. This CPU's slice of the kernel file, segment by segment, straight to its load address. */
    HPEntry ke;
    if (!HP_LookupChild(g_vol, blessed, kernel_name, &ke) || ke.isFolder) return lz_die("the System Folder has no kernel file", 0);
    lz_say(kernel_name); lz_say(": "); lz_say_hex(ke.dataFork.logicalSize); lz_say(" bytes\n");
    uint8_t fat[LZ_FAT_HEADER_SIZE];
    uint64_t kbase, ksize;
    if (HP_ReadFork(g_vol, &ke, false, 0, fat, sizeof fat) != (int64_t)sizeof fat) return lz_die("cannot read the kernel", 0);
    if (!lz_fat_find(fat, elf_machine, &kbase, &ksize)) return lz_die("the kernel file has no slice for this CPU", 0);
    if (kbase + ksize > ke.dataFork.logicalSize) return lz_die("the kernel file is truncated", 0);

    Elf64_Ehdr eh;
    if (HP_ReadFork(g_vol, &ke, false, kbase, &eh, sizeof eh) != (int64_t)sizeof eh) return lz_die("cannot read the kernel", 0);
    if (eh.ident[0] != 0x7F || eh.ident[1] != 'E' || eh.ident[2] != 'L' || eh.ident[3] != 'F' || eh.ident[4] != 2 || eh.machine != elf_machine)
        return lz_die("the kernel slice is not an ELF64 image for this CPU", 0);
    if (eh.phnum == 0 || eh.phnum > 16 || eh.phentsize != sizeof(Elf64_Phdr)) return lz_die("the kernel has odd program headers", 0);
    Elf64_Phdr ph[16];
    if (HP_ReadFork(g_vol, &ke, false, kbase + eh.phoff, ph, (uint64_t)eh.phnum * sizeof(Elf64_Phdr)) != (int64_t)(eh.phnum * sizeof(Elf64_Phdr)))
        return lz_die("cannot read the kernel's program headers", 0);
    uint64_t lo = ~0ULL, hi = 0;
    for (unsigned i = 0; i < eh.phnum; i++) {
        if (ph[i].type != PT_LOAD || !ph[i].memsz) continue;
        uint64_t base = ph[i].paddr & ~0xFFFULL, end = (ph[i].paddr + ph[i].memsz + 0xFFF) & ~0xFFFULL;
        uint64_t at = base;                   /* loader-code memory: firmware that enforces W^X keeps it executable */
        if ((st = BS->AllocatePages(AllocateAddr, LoaderCode, (end - base) >> 12, &at))) {
            lz_say("segment at "); lz_say_hex(ph[i].paddr); lz_say(": "); return lz_die("cannot claim the kernel's load address", st);
        }
        memset((void *)base, 0, end - base);
        if (HP_ReadFork(g_vol, &ke, false, kbase + ph[i].offset, (void *)ph[i].paddr, ph[i].filesz) != (int64_t)ph[i].filesz) return lz_die("cannot read a kernel segment", 0);
        if (ph[i].paddr < lo) lo = ph[i].paddr;
        if (end > hi) hi = end;
    }
    if (lo >= hi) return lz_die("the kernel has no loadable segment", 0);
    b->entry = eh.entry; b->lo = lo; b->hi = hi;
    lz_say("kernel at "); lz_say_hex(lo); lz_say(" - "); lz_say_hex(hi); lz_say(", entry "); lz_say_hex(eh.entry); lz_say("\n");

    /* 4. The device tree the firmware built. */
    b->dtb = 0;
    for (UINTN i = 0; i < ST->NumberOfTableEntries; i++)
        if (guid_eq(&ST->ConfigurationTable[i].VendorGuid, &GUID_DTB)) b->dtb = (uint64_t)ST->ConfigurationTable[i].VendorTable;
    lz_say("device tree at "); lz_say_hex(b->dtb);
    if (!b->dtb) lz_say(" (the firmware gave none)");
    lz_say("\n");
    return EFI_SUCCESS;
}

EFI_STATUS lz_exit_boot_services(LzBoot *b)
{
    EFI_BOOT_SERVICES *BS = b->st->BootServices;
    EFI_STATUS st;
    uint64_t mm = 0; UINTN mmsz, key, dsize; uint32_t dver;
    if ((st = BS->AllocatePages(0, LoaderData, 16, &mm))) return lz_die("no memory for the memory map", st);
    for (int tries = 0; tries < 8; tries++) {         /* the map changes under us, so ask until the key is current */
        mmsz = 16 * 4096;
        if ((st = BS->GetMemoryMap(&mmsz, (EFI_MEMORY_DESCRIPTOR *)mm, &key, &dsize, &dver))) return lz_die("cannot read the memory map", st);
        if (!(st = BS->ExitBootServices(b->image, key))) return EFI_SUCCESS;
    }
    return lz_die("cannot leave boot services", st);
}

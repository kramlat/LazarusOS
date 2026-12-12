#include "bootelf.h"

#define LoaderCode            1
#define LoaderData            2
#define AllocateAddr          2
#define FILE_MODE_READ        1ULL
#define EFI_LOAD_ERROR        EFI_ERR(1)
#define PT_LOAD               1

typedef struct { uint8_t ident[16]; uint16_t type, machine; uint32_t version; uint64_t entry, phoff, shoff;
                 uint32_t flags; uint16_t ehsize, phentsize, phnum, shentsize, shnum, shstrndx; } Elf64_Ehdr;
typedef struct { uint32_t type, flags; uint64_t offset, vaddr, paddr, filesz, memsz, align; } Elf64_Phdr;

static const EFI_GUID GUID_LOADED_IMAGE = {0x5B1B31A1, 0x9562, 0x11d2, {0x8E,0x3F,0x00,0xA0,0xC9,0x69,0x72,0x3B}};
static const EFI_GUID GUID_SIMPLE_FS    = {0x964E5B22, 0x6459, 0x11D2, {0x8E,0x39,0x00,0xA0,0xC9,0x69,0x72,0x3B}};
static const EFI_GUID GUID_FILE_INFO    = {0x09576e92, 0x6d3f, 0x11d2, {0x8e,0x39,0x00,0xa0,0xc9,0x69,0x72,0x3b}};
static const EFI_GUID GUID_DTB          = {0xb1b621d5, 0xf19c, 0x41a5, {0x83,0x0b,0xd9,0x15,0x2c,0x69,0xaa,0xe0}};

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

EFI_STATUS lz_load_kernel(EFI_HANDLE image, EFI_SYSTEM_TABLE *st_, const CHAR16 *kernel_name, uint16_t elf_machine, LzBoot *b)
{
    EFI_BOOT_SERVICES *BS = ST->BootServices;
    EFI_STATUS st;
    b->image = image; b->st = st_;

    BS->SetWatchdogTimer(0, 0, 0, 0);             /* the firmware resets us after 5 minutes otherwise */

    /* The volume we were started from, and the kernel in its root. */
    EFI_LOADED_IMAGE *li = 0;
    if ((st = BS->HandleProtocol(image, &GUID_LOADED_IMAGE, (void **)&li)) || !li) return lz_die("no loaded-image protocol", st);
    EFI_SIMPLE_FS *fs = 0;
    if ((st = BS->HandleProtocol(li->DeviceHandle, &GUID_SIMPLE_FS, (void **)&fs)) || !fs) return lz_die("the boot volume is not readable", st);
    EFI_FILE *root = 0, *f = 0;
    if ((st = fs->OpenVolume(fs, &root))) return lz_die("cannot open the boot volume", st);
    if ((st = root->Open(root, &f, kernel_name, FILE_MODE_READ, 0))) return lz_die("the kernel is not on the boot volume", st);

    uint8_t info[256];                            /* EFI_FILE_INFO: the size is the second 64-bit word */
    UINTN isz = sizeof info;
    if ((st = f->GetInfo(f, &GUID_FILE_INFO, &isz, info))) return lz_die("cannot size the kernel", st);
    UINTN fsize = (UINTN)((uint64_t *)info)[1];
    uint64_t fa = 0;
    if ((st = BS->AllocatePages(0, LoaderData, (fsize + 0xFFF) >> 12, &fa))) return lz_die("no memory for the kernel file", st);
    UINTN got = fsize;
    if ((st = f->Read(f, &got, (void *)fa)) || got != fsize) return lz_die("cannot read the kernel", st);
    f->Close(f); root->Close(root);
    lz_say("kernel file: "); lz_say_hex(fsize); lz_say(" bytes\n");

    /* The ELF64 segments, at their physical addresses. */
    const Elf64_Ehdr *eh = (const Elf64_Ehdr *)fa;
    if (fsize < sizeof *eh || eh->ident[0] != 0x7F || eh->ident[1] != 'E' || eh->ident[2] != 'L' || eh->ident[3] != 'F' ||
        eh->ident[4] != 2 || eh->machine != elf_machine) return lz_die("the kernel is not an ELF64 image for this CPU", 0);
    uint64_t lo = ~0ULL, hi = 0;
    for (unsigned i = 0; i < eh->phnum; i++) {
        const Elf64_Phdr *ph = (const Elf64_Phdr *)(fa + eh->phoff + (uint64_t)i * eh->phentsize);
        if (ph->type != PT_LOAD || !ph->memsz) continue;
        uint64_t base = ph->paddr & ~0xFFFULL, end = (ph->paddr + ph->memsz + 0xFFF) & ~0xFFFULL;
        uint64_t a = base;                    /* loader-code memory: firmware that enforces W^X keeps it executable */
        if ((st = BS->AllocatePages(AllocateAddr, LoaderCode, (end - base) >> 12, &a))) {
            lz_say("segment at "); lz_say_hex(ph->paddr); lz_say(": "); return lz_die("cannot claim the kernel's load address", st);
        }
        memset((void *)base, 0, end - base);
        memcpy((void *)ph->paddr, (const void *)(fa + ph->offset), ph->filesz);
        if (ph->paddr < lo) lo = ph->paddr;
        if (end > hi) hi = end;
    }
    if (lo >= hi) return lz_die("the kernel has no loadable segment", 0);
    b->entry = eh->entry; b->lo = lo; b->hi = hi;
    lz_say("kernel at "); lz_say_hex(lo); lz_say(" - "); lz_say_hex(hi); lz_say(", entry "); lz_say_hex(eh->entry); lz_say("\n");

    /* The device tree the firmware built. */
    b->dtb = 0;
    for (UINTN i = 0; i < ST->NumberOfTableEntries; i++)
        if (guid_eq(&ST->ConfigurationTable[i].VendorGuid, &GUID_DTB)) b->dtb = (uint64_t)ST->ConfigurationTable[i].VendorTable;
    lz_say("device tree at "); lz_say_hex(b->dtb); lz_say("");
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

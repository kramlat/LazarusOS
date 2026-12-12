/*
 * bootaa64.c - LazarusOS EFI loader for aarch64 (stage 1)
 *
 * The aarch64 sibling of bootx86_64.c: a freestanding UEFI application that finds kernel8.elf on the volume it was started from
 * (the FAT EFI System Partition), loads the ELF64 segments at their physical addresses, leaves boot services, and enters the kernel
 * the way the firmware-less boot does: MMU and caches off, x0 = the device tree blob (taken from the firmware's configuration
 * table) - so arm64_boot_main() works unchanged. The HFS+ System Folder, the Toolbox ROM and the video-mode choice come with the
 * fat kernel; this stage proves the toolchain, the PE image and the firmware handoff.
 */

#include "../efi.h"

#define LoaderData            2
#define AllocateAddr          2
#define FILE_MODE_READ        1ULL
#define EFI_NOT_FOUND         EFI_ERR(14)
#define EFI_LOAD_ERROR        EFI_ERR(1)
#define PT_LOAD               1
#define EM_AARCH64            183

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

static void say(const char *s) {
    CHAR16 buf[128]; size_t n = 0;
    for (;; s++) {
        if (*s == '\n' && n < 126) buf[n++] = '\r';
        if (n >= 126 || !*s) { buf[n] = 0; ST->ConOut->OutputString(ST->ConOut, buf); n = 0; if (!*s) return; }
        buf[n++] = (CHAR16)(uint8_t)*s;
    }
}

static void say_hex(uint64_t v) {
    char b[19] = "0x"; int i = 2;
    for (int s = 60; s >= 0; s -= 4) b[i++] = "0123456789abcdef"[(v >> s) & 15];
    b[i] = 0; say(b);
}

static int guid_eq(const EFI_GUID *a, const EFI_GUID *b) { return !__builtin_memcmp(a, b, sizeof *a); }

static EFI_STATUS die(const char *msg, EFI_STATUS st) {
    say("LAZARUS: "); say(msg); say(" ("); say_hex(st); say(")\n");
    return st ? st : EFI_LOAD_ERROR;
}

/* Hands over to the kernel: cleans the loaded image to the point of coherency, turns the MMU and caches off (the kernel's own
 * boot code expects a bare machine), and jumps with x0 = dtb. Never returns. */
__attribute__((noreturn)) static void enter_kernel(uint64_t entry, uint64_t dtb, uint64_t lo, uint64_t hi) {
    for (uint64_t a = lo & ~63ULL; a < hi; a += 64) __asm__ volatile("dc civac, %0" :: "r"(a) : "memory");
    __asm__ volatile(
        "dsb sy\n"
        "mrs x3, CurrentEL\n"
        "cmp x3, #8\n"
        "b.eq 1f\n"
        "mrs x3, sctlr_el1\n"
        "mov x4, #0x1005\n"                                        /* M, C, I */
        "bic x3, x3, x4\n"
        "msr sctlr_el1, x3\n"
        "b 2f\n"
        "1: mrs x3, sctlr_el2\n"
        "mov x4, #0x1005\n"
        "bic x3, x3, x4\n"
        "msr sctlr_el2, x3\n"
        "2: isb\n"
        "ic iallu\n"
        "dsb nsh\n"
        "isb\n"
        "mov x0, %1\n"
        "mov x1, xzr\n"
        "mov x2, xzr\n"
        "mov x3, xzr\n"
        "br %0\n"
        :: "r"(entry), "r"(dtb) : "x0", "x1", "x2", "x3", "x4", "memory");
    __builtin_unreachable();
}

EFI_STATUS EFIAPI efi_main(EFI_HANDLE image, EFI_SYSTEM_TABLE *st_);
EFI_STATUS EFIAPI efi_main(EFI_HANDLE image, EFI_SYSTEM_TABLE *st_)
{
    ST = st_;
    EFI_BOOT_SERVICES *BS = ST->BootServices;
    EFI_STATUS st;

    BS->SetWatchdogTimer(0, 0, 0, 0);             /* the firmware resets us after 5 minutes otherwise */
    say("LazarusOS EFI loader (bootaa64)\n");

    /* 1. The volume we were started from, and kernel8.elf on it. */
    EFI_LOADED_IMAGE *li = 0;
    if ((st = BS->HandleProtocol(image, &GUID_LOADED_IMAGE, (void **)&li)) || !li) return die("no loaded-image protocol", st);
    EFI_SIMPLE_FS *fs = 0;
    if ((st = BS->HandleProtocol(li->DeviceHandle, &GUID_SIMPLE_FS, (void **)&fs)) || !fs) return die("the boot volume is not readable", st);
    EFI_FILE *root = 0, *f = 0;
    if ((st = fs->OpenVolume(fs, &root))) return die("cannot open the boot volume", st);
    static const CHAR16 name[] = { 'k','e','r','n','e','l','8','.','e','l','f', 0 };
    if ((st = root->Open(root, &f, name, FILE_MODE_READ, 0))) return die("kernel8.elf not found on the boot volume", st);

    uint8_t info[256];                            /* EFI_FILE_INFO: the size is the second 64-bit word */
    UINTN isz = sizeof info;
    if ((st = f->GetInfo(f, &GUID_FILE_INFO, &isz, info))) return die("cannot size kernel8.elf", st);
    UINTN fsize = (UINTN)((uint64_t *)info)[1];
    uint64_t fa = 0;
    if ((st = BS->AllocatePages(0, LoaderData, (fsize + 0xFFF) >> 12, &fa))) return die("no memory for kernel8.elf", st);
    UINTN got = fsize;
    if ((st = f->Read(f, &got, (void *)fa)) || got != fsize) return die("cannot read kernel8.elf", st);
    f->Close(f); root->Close(root);
    say("kernel8.elf: "); say_hex(fsize); say(" bytes\n");

    /* 2. The ELF64 segments, at their physical addresses. */
    const Elf64_Ehdr *eh = (const Elf64_Ehdr *)fa;
    if (fsize < sizeof *eh || eh->ident[0] != 0x7F || eh->ident[1] != 'E' || eh->ident[2] != 'L' || eh->ident[3] != 'F' ||
        eh->ident[4] != 2 || eh->machine != EM_AARCH64) return die("kernel8.elf is not an aarch64 ELF64 image", 0);
    uint64_t lo = ~0ULL, hi = 0;
    for (unsigned i = 0; i < eh->phnum; i++) {
        const Elf64_Phdr *ph = (const Elf64_Phdr *)(fa + eh->phoff + (uint64_t)i * eh->phentsize);
        if (ph->type != PT_LOAD || !ph->memsz) continue;
        uint64_t base = ph->paddr & ~0xFFFULL, end = (ph->paddr + ph->memsz + 0xFFF) & ~0xFFFULL;
        uint64_t a = base;
        if ((st = BS->AllocatePages(AllocateAddr, LoaderData, (end - base) >> 12, &a))) {
            say("segment at "); say_hex(ph->paddr); say(": "); return die("cannot claim the kernel's load address", st);
        }
        memset((void *)base, 0, end - base);
        memcpy((void *)ph->paddr, (const void *)(fa + ph->offset), ph->filesz);
        if (ph->paddr < lo) lo = ph->paddr;
        if (end > hi) hi = end;
    }
    if (lo >= hi) return die("kernel8.elf has no loadable segment", 0);
    say("kernel at "); say_hex(lo); say(" - "); say_hex(hi); say(", entry "); say_hex(eh->entry); say("\n");

    /* 3. The device tree the firmware built. */
    uint64_t dtb = 0;
    for (UINTN i = 0; i < ST->NumberOfTableEntries; i++)
        if (guid_eq(&ST->ConfigurationTable[i].VendorGuid, &GUID_DTB)) dtb = (uint64_t)ST->ConfigurationTable[i].VendorTable;
    say("device tree at "); say_hex(dtb); say("\n");

    /* 4. Leave boot services; the memory map changes under us, so ask until the key is current. */
    uint64_t mm = 0; UINTN mmsz, key, dsize; uint32_t dver;
    if ((st = BS->AllocatePages(0, LoaderData, 16, &mm))) return die("no memory for the memory map", st);
    for (int tries = 0; tries < 8; tries++) {
        mmsz = 16 * 4096;
        if ((st = BS->GetMemoryMap(&mmsz, (EFI_MEMORY_DESCRIPTOR *)mm, &key, &dsize, &dver))) return die("cannot read the memory map", st);
        if (!(st = BS->ExitBootServices(image, key))) enter_kernel(eh->entry, dtb, lo, hi);
    }
    return die("cannot leave boot services", st);
}

/* LoaderServices.h - routines the EFI loader leaves resident for the kernel.
 *
 * The loader image stays in memory (its pages are never given back), so a few self-contained
 * routines in it can be called by the kernel after it takes over - the loader is part of the
 * toolkit, not only something that runs once. The loader hands the kernel a pointer to this table
 * in a private Multiboot2 tag (MB2_TAG_LOADER_SERVICES); the routines use the framebuffer the loader
 * set up and touch nothing else, so they are safe from any fault or panic path.
 *
 * The functions are built by the loader's toolchain, so they use the Microsoft x64 calling
 * convention (the UEFI one); declare calls through the ms_abi types below. */
#ifndef LOADER_SERVICES_H
#define LOADER_SERVICES_H
#include <stdint.h>

#define LOADER_SERVICES_MAGIC 0x4356534Cu            /* 'LSVC' */
#define MB2_TAG_LOADER_SERVICES 0x4C5A5203u          /* private Multiboot2 tag: u64 address of the table */

typedef struct LoaderServices {
    uint32_t magic;                                  /* LOADER_SERVICES_MAGIC */
    uint32_t version;                                /* 3 */
    uint32_t size;                                   /* sizeof(LoaderServices) */
    uint32_t reserved;
    /* The Sad Sun: black screen, a sad sun, two rows of eight hex digits (code1 above code2), the
     * "Taps" death chime on the PC speaker; never returns. */
    __attribute__((ms_abi, noreturn)) void (*sad_sun)(uint32_t code1, uint32_t code2);
    /* PICT -16506: the smiling sun picture the startup card shows (version 2) */
    const uint8_t* startup_pict;
    uint32_t       startup_pict_size;
    uint32_t       reserved2;
    /* The System Error dialog (version 3): "Sorry, a system error occurred." with a Jolly Roger, the
     * error's name and its classic ID, and a Restart button; for a fatal fault while the system runs
     * (the Sad Sun is for failures before it is up). dsat is DSAT 2 from the System file - the frame,
     * icon, strings, button and error-code table the dialog is drawn from; NULL uses a built-in copy.
     * Never returns. */
    __attribute__((ms_abi, noreturn)) void (*system_error)(uint32_t id, const char* name, const uint8_t* dsat, uint32_t dsatSize);
} LoaderServices;

#endif

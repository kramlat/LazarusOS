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
    uint32_t version;                                /* 5 */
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
    /* PRAM (version 4): the 256-byte parameter RAM, kept in the firmware's NVRAM as the EFI variable "PRAM"
     * (a LazarusOS vendor GUID; non-volatile, boot + runtime access), through the UEFI runtime services the
     * loader holds. Both take a 256-byte buffer and return 1 on success, 0 on failure (no variable yet,
     * no NVRAM, ...). */
    __attribute__((ms_abi)) int (*pram_load)(uint8_t* buf256);
    __attribute__((ms_abi)) int (*pram_store)(const uint8_t* buf256);
    /* The clock (version 5): the firmware's own time service (UEFI GetTime), the system's source of the date and
     * time; the CMOS RTC is only the fallback. Fills year (full), month 1-12, day, hour 0-23, minute, second;
     * returns 1 on success, 0 if the firmware has no usable time. */
    __attribute__((ms_abi)) int (*time_get)(uint16_t* year, uint8_t* month, uint8_t* day, uint8_t* hour, uint8_t* minute, uint8_t* second);
    /* Reset and power (version 6): the firmware's ResetSystem. type 0 = cold reset, 1 = warm reset, 2 = shut down.
     * Does not return when it works. */
    __attribute__((ms_abi)) void (*reset_system)(int type);
    /* The debug log (version 7): the kernel hands over its driver log (len <= 8192 bytes of text); the loader keeps it in the firmware's NVRAM
     * as the EFI variable "LZDEBUG", and on the NEXT boot writes it to \LZDEBUG.TXT on the EFI System Partition (a FAT volume any computer
     * can read) and deletes the variable. For machines with no serial port and no working input. Returns 1 on success. */
    __attribute__((ms_abi)) int (*debug_store)(const char* text, uint32_t len);
} LoaderServices;

#endif

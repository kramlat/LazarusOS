/*
 * efi.h - the few UEFI structures the loaders need, declared here so no gnu-efi install is required.
 * Shared by the x86_64 and aarch64 loaders; EFIAPI is the Microsoft x64 convention on x86_64 and the plain AAPCS64 on aarch64.
 */
#ifndef LZ_EFI_H
#define LZ_EFI_H

#include <stdint.h>
#include <stddef.h>

typedef uint64_t UINTN;
typedef uint16_t CHAR16;
typedef void *EFI_HANDLE;
typedef UINTN EFI_STATUS;
#if defined(__x86_64__)
#define EFIAPI __attribute__((ms_abi))
#else
#define EFIAPI
#endif
#define EFI_SUCCESS 0
#define EFI_ERR(x) ((UINTN)(x) | (1ULL << 63))
#define EFI_BUFFER_TOO_SMALL EFI_ERR(5)

typedef struct { uint32_t a; uint16_t b, c; uint8_t d[8]; } EFI_GUID;

typedef struct { uint64_t Signature; uint32_t Revision, HeaderSize, CRC32, Reserved; } EFI_TABLE_HEADER;

typedef struct {
    uint32_t Type; uint32_t Pad;
    uint64_t PhysicalStart, VirtualStart, NumberOfPages, Attribute;
} EFI_MEMORY_DESCRIPTOR;

struct EFI_SIMPLE_TEXT_OUTPUT;
typedef struct EFI_SIMPLE_TEXT_OUTPUT {
    void *Reset;
    EFI_STATUS (EFIAPI *OutputString)(struct EFI_SIMPLE_TEXT_OUTPUT *, const CHAR16 *);
    void *rest[8];
} EFI_SIMPLE_TEXT_OUTPUT;

typedef struct {
    EFI_TABLE_HEADER Hdr;
    void *RaiseTPL, *RestoreTPL;
    EFI_STATUS (EFIAPI *AllocatePages)(int type, int memtype, UINTN pages, uint64_t *addr);
    EFI_STATUS (EFIAPI *FreePages)(uint64_t addr, UINTN pages);
    EFI_STATUS (EFIAPI *GetMemoryMap)(UINTN *size, EFI_MEMORY_DESCRIPTOR *map, UINTN *key, UINTN *dsize, uint32_t *dver);
    EFI_STATUS (EFIAPI *AllocatePool)(int memtype, UINTN size, void **buf);
    EFI_STATUS (EFIAPI *FreePool)(void *buf);
    void *CreateEvent, *SetTimer, *WaitForEvent, *SignalEvent, *CloseEvent, *CheckEvent;
    void *InstallProtocolInterface, *ReinstallProtocolInterface, *UninstallProtocolInterface;
    EFI_STATUS (EFIAPI *HandleProtocol)(EFI_HANDLE, const EFI_GUID *, void **);
    void *Reserved, *RegisterProtocolNotify, *LocateHandle, *LocateDevicePath, *InstallConfigurationTable;
    void *LoadImage, *StartImage, *Exit, *UnloadImage;
    EFI_STATUS (EFIAPI *ExitBootServices)(EFI_HANDLE, UINTN key);
    void *GetNextMonotonicCount;
    EFI_STATUS (EFIAPI *Stall)(UINTN us);
    EFI_STATUS (EFIAPI *SetWatchdogTimer)(UINTN timeout, uint64_t code, UINTN dsize, CHAR16 *data);
    void *ConnectController, *DisconnectController, *OpenProtocol, *CloseProtocol, *OpenProtocolInformation;
    void *ProtocolsPerHandle;
    EFI_STATUS (EFIAPI *LocateHandleBuffer)(int searchType, const EFI_GUID *protocol, void *key, UINTN *count, EFI_HANDLE **buf);
    EFI_STATUS (EFIAPI *LocateProtocol)(const EFI_GUID *, void *reg, void **iface);
} EFI_BOOT_SERVICES;

typedef struct { EFI_GUID VendorGuid; void *VendorTable; } EFI_CONFIGURATION_TABLE;

typedef struct {
    EFI_TABLE_HEADER Hdr;
    CHAR16 *FirmwareVendor; uint32_t FirmwareRevision;
    EFI_HANDLE ConsoleInHandle; void *ConIn;
    EFI_HANDLE ConsoleOutHandle; EFI_SIMPLE_TEXT_OUTPUT *ConOut;
    EFI_HANDLE StandardErrorHandle; EFI_SIMPLE_TEXT_OUTPUT *StdErr;
    void *RuntimeServices; EFI_BOOT_SERVICES *BootServices;
    UINTN NumberOfTableEntries; EFI_CONFIGURATION_TABLE *ConfigurationTable;
} EFI_SYSTEM_TABLE;

typedef struct { uint32_t Revision; EFI_HANDLE ParentHandle; EFI_SYSTEM_TABLE *SystemTable; EFI_HANDLE DeviceHandle; } EFI_LOADED_IMAGE;

struct EFI_FILE;
typedef struct EFI_FILE {
    uint64_t Revision;
    EFI_STATUS (EFIAPI *Open)(struct EFI_FILE *, struct EFI_FILE **, const CHAR16 *, uint64_t mode, uint64_t attr);
    EFI_STATUS (EFIAPI *Close)(struct EFI_FILE *);
    EFI_STATUS (EFIAPI *Delete)(struct EFI_FILE *);
    EFI_STATUS (EFIAPI *Read)(struct EFI_FILE *, UINTN *size, void *buf);
    EFI_STATUS (EFIAPI *Write)(struct EFI_FILE *, UINTN *size, const void *buf);
    void *GetPosition, *SetPosition;
    EFI_STATUS (EFIAPI *GetInfo)(struct EFI_FILE *, const EFI_GUID *, UINTN *size, void *buf);
} EFI_FILE;

typedef struct {
    uint64_t Revision;
    EFI_STATUS (EFIAPI *OpenVolume)(void *, EFI_FILE **);
} EFI_SIMPLE_FS;

typedef struct { uint32_t R, G, B, X; } EFI_PIXEL_BITMASK;
typedef struct {
    uint32_t Version, HRes, VRes, PixelFormat;
    EFI_PIXEL_BITMASK Mask; uint32_t PixelsPerScanLine;
} EFI_GOP_INFO;
typedef struct {
    uint32_t MaxMode, Mode; EFI_GOP_INFO *Info; UINTN InfoSize;
    uint64_t FrameBufferBase; UINTN FrameBufferSize;
} EFI_GOP_MODE;
typedef struct EFI_GOP {
    EFI_STATUS (EFIAPI *QueryMode)(struct EFI_GOP *, uint32_t, UINTN *, EFI_GOP_INFO **);
    EFI_STATUS (EFIAPI *SetMode)(struct EFI_GOP *, uint32_t);
    void *Blt;
    EFI_GOP_MODE *Mode;
} EFI_GOP;

static const EFI_GUID GUID_BLOCK_IO    = {0x964E5B21, 0x6459, 0x11D2, {0x8E,0x39,0x00,0xA0,0xC9,0x69,0x72,0x3B}};
static const EFI_GUID GUID_GOP          = {0x9042a9de, 0x23dc, 0x4a38, {0x96,0xfb,0x7a,0xde,0xd0,0x80,0x51,0x6a}};
static const EFI_GUID GUID_ACPI20       = {0x8868e871, 0xe4f1, 0x11d3, {0xbc,0x22,0x00,0x80,0xc7,0x3c,0x50,0x81}};
static const EFI_GUID GUID_ACPI10       = {0xeb9d2d30, 0x2d88, 0x11d3, {0x9a,0x16,0x00,0x90,0x27,0x3f,0xc1,0x4d}};

typedef struct { uint32_t MediaId; uint8_t RemovableMedia, MediaPresent, LogicalPartition, ReadOnly, WriteCaching;
                 uint32_t BlockSize, IoAlign; uint64_t LastBlock; } EFI_BLOCK_IO_MEDIA;
typedef struct EFI_BLOCK_IO {
    uint64_t Revision; EFI_BLOCK_IO_MEDIA *Media; void *Reset;
    EFI_STATUS (EFIAPI *ReadBlocks)(struct EFI_BLOCK_IO *, uint32_t mediaId, uint64_t lba, UINTN size, void *buf);
} EFI_BLOCK_IO;


#endif /* LZ_EFI_H */

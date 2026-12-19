/* atom.h - an interpreter for the byte code in AMD's ATOM video BIOS (the command tables the card's own BIOS runs to set it up).
 *
 * The video BIOS carries, besides its data tables, small programs - "command tables" - for every job the display hardware needs:
 * programming a pixel clock, setting a CRTC's timing, turning an encoder or a transmitter on, a DisplayPort AUX or an I2C transaction.
 * They are the card vendor's own code for the board as it was built (its PLLs, its PHY settings), so the driver calls them instead of
 * writing those registers itself. This file runs them: a table gets its parameters, works on the card's registers through the
 * callbacks, and leaves its results in the parameters.
 *
 * Plain C with no kernel dependencies, so it is built for the host too (tests/polaris) and run against a real VBIOS there. The byte
 * code is AMD's public ATOM format; Linux's amdgpu (MIT) was the behavioural reference. See polaris.c. */
#ifndef ATOM_H
#define ATOM_H
#include <stdint.h>
#include <stdbool.h>

typedef struct {
    uint32_t (*reg_read)(void* ctx, uint32_t reg);                /* a register by dword index */
    void     (*reg_write)(void* ctx, uint32_t reg, uint32_t value);
    void     (*delay_us)(void* ctx, uint32_t us);
    void*    ctx;
} AtomCard;

typedef struct {
    const uint8_t* rom; uint32_t len;
    uint16_t cmdTables, dataTables;                              /* the master command and data table lists */
    uint16_t iio[256];                                           /* indirect I/O programs, by port */
    uint32_t* scratch; uint32_t scratchBytes;                    /* the "frame buffer" scratch area tables use (FB arguments) */
    AtomCard card;
    /* the machine's state while a table runs */
    uint32_t dataBlock, regBlock, fbBase, ioMode, ioAttr, shift, divmul[2];
    bool csEqual, csAbove;
    int depth;
    uint32_t ops; uint64_t delayed;                              /* work done by the current call: the runaway guards */
    char error[96];                                              /* why the last call failed ("" when it did not) */
} AtomBios;

enum {  /* command tables used here, by their index in the master list */
    kAtomDIGxEncoderControl = 4, kAtomSetPixelClock = 12, kAtomEnableDispPowerGating = 13, kAtomEnableScaler = 33,
    kAtomBlankCRTC = 34, kAtomEnableCRTC = 35, kAtomSetCRTC_OverScan = 40, kAtomSelectCRTC_Source = 42,
    kAtomUpdateCRTC_DoubleBufferRegisters = 44, kAtomSetDCEClock = 46, kAtomSetCRTC_UsingDTDTiming = 49,
    kAtomProcessI2cChannelTransaction = 54, kAtomUNIPHYTransmitterControl = 76, kAtomProcessAuxChannelTransaction = 78,
    kAtomDPEncoderService = 79
};
enum {  /* data tables used here */
    kAtomDataFirmwareInfo = 4, kAtomDataGPIO_I2C_Info = 10, kAtomDataVRAM_UsageByFirmware = 11, kAtomDataGPIO_Pin_LUT = 12,
    kAtomDataObject_Header = 22
};

bool Atom_Init(AtomBios* a, const uint8_t* rom, uint32_t len, AtomCard card, uint32_t* scratch, uint32_t scratchBytes);
bool Atom_CmdRevision(const AtomBios* a, int index, uint8_t* frev, uint8_t* crev);
bool Atom_DataTable(const AtomBios* a, int index, uint16_t* offset, uint16_t* size, uint8_t* frev, uint8_t* crev);
bool Atom_Execute(AtomBios* a, int index, void* params, uint32_t paramBytes);   /* params are read and written back */

#endif

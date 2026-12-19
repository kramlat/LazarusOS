/* polaris_gfx.c - Polaris stage 3: the engines - command processor, SDMA and the page tables that let them reach system memory.
 *
 * After the display ladder (polaris_dce.c) this brings up what draws and copies, again as a ladder where each rung runs only when the
 * one before it checked out and the log is put in NVRAM before the rungs that touch what the screen depends on:
 *
 *   1  arena    a megabyte of VRAM after the two scanout buffers: rings, write-back words, test buffers, the page table
 *   2  gfx      the RLC and the command processor's three microcode images are written straight to their engines (AMD's way before
 *               the SMU firmware loaded them - this driver has no SMU), a ring in VRAM is started, and a SET_UCONFIG_REG packet
 *               must change a scratch register
 *   3  packets  through that ring: a fence word written by WRITE_DATA, a buffer filled and a buffer copied by DMA_DATA, each checked
 *               by reading VRAM back
 *   4  sdma     the same for SDMA 0: microcode, ring, a linear write, a fill and a copy
 *   5  gart     the GPU's page table for system memory: a table in VRAM, one 64 MiB window; then an engine writes and copies into a
 *               system-memory buffer through it, and the ring test is repeated to show VRAM still works under translation
 *   6  shader   a SPIR-V compute shader is compiled to GCN (gcn.c), run on the compute units through the ring, and its results checked
 *
 * Nothing here is board-tested: whether the card accepts microcode written directly, without the SMU, is exactly what this ladder
 * finds out. A rung that fails logs what it saw and stops the ladder; the display is not affected. Register offsets and packet layouts
 * are AMD's public ones (the GFX 8, GMC 8 and OSS 3 register headers, PM4); Linux's amdgpu is a behavioural reference only. */
#include <stdint.h>
#include <string.h>
#include "Platform/x86_64/polaris.h"
#include "Platform/x86_64/polaris_fw.h"
#include "Platform/x86_64/gcn.h"
#include "Platform/x86_64/polaris_gcn_test.h"
#include "Platform/x86_64/diaglog.h"
#include "Platform/include/serial.h"
#include "MemoryMgr/MemoryManager.h"
#include "stdio.h"

/* ---- registers (dword indices) ---- */
#define mmMM_INDEX                 0x0000
#define mmMM_DATA                  0x0001
#define mmSRBM_GFX_CNTL            0x0391
#define mmVM_L2_CNTL               0x0500
#define mmVM_L2_CNTL2              0x0501
#define mmVM_L2_CNTL3              0x0502
#define mmVM_CONTEXT0_CNTL         0x0504
#define mmVM_CONTEXT0_CNTL2        0x050C
#define mmVM_INVALIDATE_REQUEST    0x051E
#define mmVM_CONTEXT0_PROTECTION_FAULT_DEFAULT_ADDR 0x0546
#define mmVM_CONTEXT0_PAGE_TABLE_BASE_ADDR 0x054F
#define mmVM_CONTEXT0_PAGE_TABLE_START_ADDR 0x0557
#define mmVM_CONTEXT0_PAGE_TABLE_END_ADDR 0x055F
#define mmVM_L2_CNTL4              0x0578
#define mmMC_VM_FB_LOCATION        0x0809
#define mmMC_VM_SYSTEM_APERTURE_LOW_ADDR 0x080D
#define mmMC_VM_SYSTEM_APERTURE_HIGH_ADDR 0x080E
#define mmMC_VM_MX_L1_TLB_CNTL     0x0819
#define mmHDP_MEM_COHERENCY_FLUSH_CNTL 0x1520
#define mmSH_MEM_BASES             0x230A
#define mmSH_MEM_APE1_BASE         0x230B
#define mmSH_MEM_APE1_LIMIT        0x230C
#define mmSH_MEM_CONFIG            0x230D
#define mmGRBM_SOFT_RESET          0x2008
#define mmCP_ME_CNTL               0x21B6
#define mmCP_RB0_RPTR              0x21C0
#define mmCP_RB_WPTR_DELAY         0x21C1
#define mmCP_RB0_BASE              0x3040
#define mmCP_RB0_CNTL              0x3041
#define mmCP_RB0_RPTR_ADDR         0x3043
#define mmCP_RB0_RPTR_ADDR_HI      0x3044
#define mmCP_RB0_WPTR              0x3045
#define mmCP_DEVICE_ID             0x304B
#define mmCP_ENDIAN_SWAP           0x3050
#define mmCP_RB_VMID               0x3051
#define mmCP_MAX_CONTEXT           0x30AE
#define mmCP_RB0_BASE_HI           0x30B1
#define mmSDMA0_UCODE_ADDR         0x3400
#define mmSDMA0_UCODE_DATA         0x3401
#define mmSDMA0_F32_CNTL           0x3412
#define mmSDMA0_GFX_RB_CNTL        0x3480
#define mmSDMA0_GFX_RB_BASE        0x3481
#define mmSDMA0_GFX_RB_BASE_HI     0x3482
#define mmSDMA0_GFX_RB_RPTR        0x3483
#define mmSDMA0_GFX_RB_WPTR        0x3484
#define mmSDMA0_GFX_RB_RPTR_ADDR_HI 0x3488
#define mmSDMA0_GFX_RB_RPTR_ADDR_LO 0x3489
#define mmSDMA0_GFX_IB_CNTL        0x348A
#define mmSDMA0_GFX_IB_RPTR        0x348B
#define mmSDMA0_GFX_IB_OFFSET      0x348C
#define mmSDMA0_GFX_DOORBELL       0x3492
#define mmSCRATCH_REG0             0xC040
#define mmRLC_CNTL                 0xEC00
#define mmRLC_PG_CNTL              0xEC43
#define mmRLC_CGCG_CGLS_CTRL       0xEC49
#define mmRLC_CGCG_CGLS_CTRL_3D    0xEC9D
#define mmCP_PFP_UCODE_ADDR        0xF814
#define mmCP_PFP_UCODE_DATA        0xF815
#define mmCP_ME_RAM_WADDR          0xF816
#define mmCP_ME_RAM_DATA           0xF817
#define mmCP_CE_UCODE_ADDR         0xF818
#define mmCP_CE_UCODE_DATA         0xF819
#define mmRLC_GPM_UCODE_ADDR       0xF83C
#define mmRLC_GPM_UCODE_DATA       0xF83D

/* ---- the arena in VRAM (offsets from its start) ---- */
enum {
    kArenaBytes = 0x100000,
    kCpRing = 0x00000, kRingBytes = 0x10000,                 /* the gfx ring, 64 KiB */
    kWb = 0x10000,                                           /* write-back words: +0 CP read pointer, +4 SDMA read pointer, +8 CP marker, +16 SDMA marker */
    kDummy = 0x11000,                                        /* the page faults land on */
    kBufA = 0x20000, kBufB = 0x40000, kBufBytes = 0x10000,   /* test buffers, 64 KiB each */
    kGartTable = 0x60000,                                    /* 16384 PTEs: a 64 MiB window */
    kSdmaRing = 0x80000,
    kShader = 0x90000                                        /* a compiled shader (256-byte aligned) */
};
#define kGartPages 16384u
#define kGartBytes (kGartPages * 4096ull)

static struct {
    PolarisCard c;
    uint8_t* arena; uint64_t mc;                             /* the arena: CPU address, GPU address */
    uint32_t cpWptr, sdmaWptr;
    uint64_t gartVa; uint8_t* sys; uint8_t* sysRaw;          /* the GART window's GPU address; the system buffer mapped into it (aligned, raw Ptr) */
    bool cpOk, sdmaOk;
} G;

static void log_line(const char* s) { serial_puts(s); }
static void logf(const char* what, const char* msg) { char b[220]; snprintf(b, sizeof b, "[GPU] Polaris gfx: %s%s\n", what, msg); log_line(b); }

/* ---- registers ---- */
static uint32_t rd(uint32_t r) {
    if ((uint64_t)r * 4 < G.c.regBytes) return G.c.regs[r];
    G.c.regs[mmMM_INDEX] = r * 4; return G.c.regs[mmMM_DATA];
}
static void wr(uint32_t r, uint32_t v) {
    if ((uint64_t)r * 4 < G.c.regBytes) { G.c.regs[r] = v; return; }
    G.c.regs[mmMM_INDEX] = r * 4; G.c.regs[mmMM_DATA] = v;
}
static void wr_set(uint32_t r, uint32_t clear, uint32_t set) { wr(r, (rd(r) & ~clear) | set); }

/* ---- memory the CPU shares with the GPU: flush before reading what the GPU wrote, after writing what it reads ---- */
static void flush_range(const void* p, uint32_t bytes) {
    uintptr_t a = (uintptr_t)p & ~(uintptr_t)63, e = (uintptr_t)p + bytes;
    __asm__ volatile("mfence" ::: "memory");
    for (; a < e; a += 64) __asm__ volatile("clflush (%0)" :: "r"(a) : "memory");
    __asm__ volatile("mfence" ::: "memory");
}
static uint32_t vram_rd(const uint8_t* p) { flush_range(p, 4); return *(const volatile uint32_t*)p; }
static void vram_wr(uint8_t* p, uint32_t v) { *(volatile uint32_t*)p = v; }
static void hdp_flush(void) { wr(mmHDP_MEM_COHERENCY_FLUSH_CNTL, 1); }

/* ---- PM4 (the command processor) ---- */
#define PACKET3(op, n) (0xC0000000u | ((uint32_t)(n) << 16) | ((uint32_t)(op) << 8))
enum { kOpWriteData = 0x37, kOpDmaData = 0x50, kOpSetUconfigReg = 0x79, kUconfigStart = 0xC000, kOpDispatchDirect = 0x15, kOpEventWrite = 0x46,
       kOpSetShReg = 0x76, kShStart = 0x2C00, kOpSurfaceSync = 0x43 };

static void cp_put(uint32_t v) { vram_wr(G.arena + kCpRing + ((G.cpWptr++ & (kRingBytes / 4 - 1)) * 4), v); }

static bool cp_commit(void) {                                /* tell the engine and wait for it to have read everything */
    uint32_t last = ((G.cpWptr - 1) & (kRingBytes / 4 - 1)) * 4;
    (void)vram_rd(G.arena + kCpRing + last);                 /* a read after the writes: they have reached VRAM */
    hdp_flush();
    wr(mmCP_RB0_WPTR, G.cpWptr & (kRingBytes / 4 - 1));
    uint64_t end = Polaris_NowUs() + 200000;
    while (Polaris_NowUs() < end) if (rd(mmCP_RB0_RPTR) == (G.cpWptr & (kRingBytes / 4 - 1))) return true;
    return false;
}

static void cp_write_data(uint64_t va, uint32_t v) {
    cp_put(PACKET3(kOpWriteData, 3)); cp_put((5u << 8) | (1u << 20)); cp_put((uint32_t)va); cp_put((uint32_t)(va >> 32)); cp_put(v);
}
/* DMA_DATA: fill (src_data) or copy, dst/src selects 3 = through the L2 (what AMD uses), 0 = by address */
static void cp_dma(bool fill, uint32_t sel, uint64_t src, uint64_t dst, uint32_t bytes, uint32_t data) {
    cp_put(PACKET3(kOpDmaData, 5));
    cp_put((1u << 31) | ((fill ? 2u : sel) << 29) | (sel << 20));
    cp_put(fill ? data : (uint32_t)src); cp_put(fill ? 0 : (uint32_t)(src >> 32));
    cp_put((uint32_t)dst); cp_put((uint32_t)(dst >> 32) & 0xFF);
    cp_put(bytes & 0x1FFFFF);
}

/* ================================================================================================================================
 * Rung 2: the gfx engine */

static void load_dwords(const PolarisFw* f, uint32_t addrReg, uint32_t dataReg) {
    wr(addrReg, 0);
    for (uint32_t i = 0; i < f->codeDwords; i++) { uint32_t w; memcpy(&w, f->code + 4u * i, 4); wr(dataReg, w); }
    wr(addrReg, f->version);
}

static bool rung_gfx(char* why, int whyMax) {
    PolarisFw pfp = {0}, me = {0}, ce = {0}, rlc = {0};
    bool ok = PolarisFw_Load(G.c.chip, kPolarisFwPFP, &pfp) && PolarisFw_Load(G.c.chip, kPolarisFwME, &me) &&
              PolarisFw_Load(G.c.chip, kPolarisFwCE, &ce) && PolarisFw_Load(G.c.chip, kPolarisFwRLC, &rlc);
    if (!ok) snprintf(why, (size_t)whyMax, "the microcode images did not load");
    else {
        /* the RLC: stop, no clock or power gating, reset, load, start */
        wr_set(mmRLC_CNTL, 1, 0);
        Polaris_UDelay(100);
        wr_set(mmRLC_CGCG_CGLS_CTRL, 3, 0);
        if (G.c.chip != 12) wr_set(mmRLC_CGCG_CGLS_CTRL_3D, 3, 0);
        wr(mmRLC_PG_CNTL, 0);
        wr_set(mmGRBM_SOFT_RESET, 0, 4); Polaris_UDelay(50); wr_set(mmGRBM_SOFT_RESET, 4, 0); Polaris_UDelay(50);
        load_dwords(&rlc, mmRLC_GPM_UCODE_ADDR, mmRLC_GPM_UCODE_DATA);
        wr_set(mmRLC_CNTL, 0, 1);
        Polaris_UDelay(50);
        /* the command processor: halted while PFP, CE and ME get their code */
        wr_set(mmCP_ME_CNTL, 0, 0x15000000);
        Polaris_UDelay(50);
        load_dwords(&pfp, mmCP_PFP_UCODE_ADDR, mmCP_PFP_UCODE_DATA);
        load_dwords(&ce, mmCP_CE_UCODE_ADDR, mmCP_CE_UCODE_DATA);
        load_dwords(&me, mmCP_ME_RAM_WADDR, mmCP_ME_RAM_DATA);
        /* the ring: 64 KiB in VRAM, the read pointer written back beside it */
        uint32_t cntl = 13u | (11u << 8) | (3u << 15) | (1u << 22);          /* 8-byte units: 2^13; block 2^11; MTYPE 3; MIN_IB_AVAILSZ 1 */
        uint64_t ring = G.mc + kCpRing, wbq = G.mc + kWb;
        wr(mmCP_RB_WPTR_DELAY, 0);
        wr(mmCP_RB_VMID, 0);
        wr(mmCP_RB0_CNTL, cntl);
        wr(mmCP_RB0_CNTL, cntl | 0x80000000u);                              /* RB_RPTR_WR_ENA: the pointers can be written */
        G.cpWptr = 0;
        wr(mmCP_RB0_WPTR, 0);
        wr(mmCP_RB0_RPTR_ADDR, (uint32_t)wbq & ~3u); wr(mmCP_RB0_RPTR_ADDR_HI, (uint32_t)(wbq >> 32) & 0xFF);
        Polaris_UDelay(1000);
        wr(mmCP_RB0_CNTL, cntl);
        wr(mmCP_RB0_BASE, (uint32_t)(ring >> 8)); wr(mmCP_RB0_BASE_HI, (uint32_t)(ring >> 40));
        wr(mmCP_MAX_CONTEXT, 7); wr(mmCP_ENDIAN_SWAP, 0); wr(mmCP_DEVICE_ID, 1);
        wr_set(mmCP_ME_CNTL, 0x15000000, 0);                                /* un-halt ME, PFP, CE */
        Polaris_UDelay(50);
        /* the test: a scratch register is set through the ring */
        wr(mmSCRATCH_REG0, 0xCAFEDEAD);
        if (rd(mmSCRATCH_REG0) != 0xCAFEDEAD) { snprintf(why, (size_t)whyMax, "scratch register 0 does not hold a value written to it (reads 0x%08x)", (unsigned)rd(mmSCRATCH_REG0)); ok = false; }
        else {
            cp_put(PACKET3(kOpSetUconfigReg, 1)); cp_put(mmSCRATCH_REG0 - kUconfigStart); cp_put(0xDEADBEEF);
            bool eaten = cp_commit();
            uint64_t end = Polaris_NowUs() + 100000;
            while (Polaris_NowUs() < end && rd(mmSCRATCH_REG0) != 0xDEADBEEF) {}
            if (rd(mmSCRATCH_REG0) != 0xDEADBEEF) {
                snprintf(why, (size_t)whyMax, "ring test: scratch 0 is 0x%08x, ring read %s (CP_RB0_RPTR 0x%x of wptr 0x%x, ME_CNTL 0x%08x)", (unsigned)rd(mmSCRATCH_REG0),
                         eaten ? "to the end" : "not at all", (unsigned)rd(mmCP_RB0_RPTR), (unsigned)(G.cpWptr & (kRingBytes / 4 - 1)), (unsigned)rd(mmCP_ME_CNTL));
                ok = false;
            }
        }
    }
    PolarisFw_Free(&pfp); PolarisFw_Free(&me); PolarisFw_Free(&ce); PolarisFw_Free(&rlc);
    return ok;
}

/* ================================================================================================================================
 * The engines as the later rungs use them: write a word, fill, copy - each returning when it has happened (or false) */

typedef struct {
    const char* name;
    bool (*write)(uint64_t va, uint32_t v);                   /* a dword at a GPU address */
    bool (*fill)(uint64_t va, uint32_t bytes, uint32_t v);
    bool (*copy)(uint64_t src, uint64_t dst, uint32_t bytes);
} Engine;

static uint32_t g_dmaSel = 3;                                 /* DMA_DATA's address select: 3 (L2), or 0 if that does not work */
static uint32_t g_marker;

/* After a batch: a marker word is written behind it (in order) and waited for in VRAM. */
static bool cp_finish(void) {
    uint32_t m = ++g_marker;
    cp_write_data(G.mc + kWb + 8, m);
    if (!cp_commit()) return false;
    uint64_t end = Polaris_NowUs() + 200000;
    while (Polaris_NowUs() < end) if (vram_rd(G.arena + kWb + 8) == m) return true;
    return false;
}
static bool cp_e_write(uint64_t va, uint32_t v) { cp_write_data(va, v); return cp_finish(); }
static bool cp_e_fill(uint64_t va, uint32_t bytes, uint32_t v) { cp_dma(true, g_dmaSel, 0, va, bytes, v); return cp_finish(); }
static bool cp_e_copy(uint64_t src, uint64_t dst, uint32_t bytes) { cp_dma(false, g_dmaSel, src, dst, bytes, 0); return cp_finish(); }
static const Engine kCp = { "CP", cp_e_write, cp_e_fill, cp_e_copy };

/* ---- SDMA 0 ---- */
static void sdma_put(uint32_t v) { vram_wr(G.arena + kSdmaRing + ((G.sdmaWptr++ & (kRingBytes / 4 - 1)) * 4), v); }
static bool sdma_commit(void) {
    uint32_t last = ((G.sdmaWptr - 1) & (kRingBytes / 4 - 1)) * 4;
    (void)vram_rd(G.arena + kSdmaRing + last);
    hdp_flush();
    wr(mmSDMA0_GFX_RB_WPTR, (G.sdmaWptr & (kRingBytes / 4 - 1)) << 2);
    uint64_t end = Polaris_NowUs() + 200000;
    while (Polaris_NowUs() < end) if (rd(mmSDMA0_GFX_RB_RPTR) == ((G.sdmaWptr & (kRingBytes / 4 - 1)) << 2)) return true;
    return false;
}
static bool sdma_finish(void) {
    uint32_t m = ++g_marker;
    sdma_put(2); sdma_put((uint32_t)(G.mc + kWb + 16)); sdma_put((uint32_t)((G.mc + kWb + 16) >> 32)); sdma_put(1); sdma_put(m);
    if (!sdma_commit()) return false;
    uint64_t end = Polaris_NowUs() + 200000;
    while (Polaris_NowUs() < end) if (vram_rd(G.arena + kWb + 16) == m) return true;
    return false;
}
static bool sdma_e_write(uint64_t va, uint32_t v) { sdma_put(2); sdma_put((uint32_t)va); sdma_put((uint32_t)(va >> 32)); sdma_put(1); sdma_put(v); return sdma_finish(); }
static bool sdma_e_fill(uint64_t va, uint32_t bytes, uint32_t v) {
    sdma_put(11); sdma_put((uint32_t)va); sdma_put((uint32_t)(va >> 32)); sdma_put(v); sdma_put(bytes); return sdma_finish();
}
static bool sdma_e_copy(uint64_t src, uint64_t dst, uint32_t bytes) {
    sdma_put(1); sdma_put(bytes); sdma_put(0); sdma_put((uint32_t)src); sdma_put((uint32_t)(src >> 32)); sdma_put((uint32_t)dst); sdma_put((uint32_t)(dst >> 32));
    return sdma_finish();
}
static const Engine kSdma = { "SDMA", sdma_e_write, sdma_e_fill, sdma_e_copy };

/* ---- the checks both engines get: a word, a fill, a copy, in a 64 KiB VRAM buffer; mem is the CPU's view, gpu the GPU's ---- */
static bool check_words(const uint8_t* mem, uint32_t first, uint32_t count, uint32_t stride, uint32_t base, uint32_t step, uint32_t* bad) {
    for (uint32_t i = 0; i < count; i++) {
        uint32_t idx = first + i * stride, got = vram_rd(mem + idx * 4);
        if (got != base + step * idx) { *bad = idx; return false; }
    }
    return true;
}
static bool run_checks(const Engine* e, uint8_t* aMem, uint64_t aGpu, uint8_t* bMem, uint64_t bGpu, char* why, int whyMax) {
    uint32_t bad = 0;
    for (uint32_t i = 0; i < kBufBytes / 4; i++) vram_wr(aMem + 4u * i, 0x11110000u + i * 3u);            /* A: a pattern */
    for (uint32_t i = 0; i < kBufBytes / 4; i++) vram_wr(bMem + 4u * i, 0);
    hdp_flush();
    if (!e->write(bGpu + 0x40, 0xDEADBEEF) || vram_rd(bMem + 0x40) != 0xDEADBEEF) { snprintf(why, (size_t)whyMax, "%s: a written dword did not arrive (reads 0x%08x)", e->name, (unsigned)vram_rd(bMem + 0x40)); return false; }
    if (!e->copy(aGpu, bGpu, kBufBytes) || !check_words(bMem, 0, kBufBytes / 4, 1, 0x11110000u, 3u, &bad)) {
        snprintf(why, (size_t)whyMax, "%s: a 64 KiB copy is wrong at dword %u (reads 0x%08x)", e->name, (unsigned)bad, (unsigned)vram_rd(bMem + 4u * bad)); return false;
    }
    if (!e->fill(bGpu, kBufBytes, 0xA5A5A5A5u)) { snprintf(why, (size_t)whyMax, "%s: a fill did not finish", e->name); return false; }
    for (uint32_t i = 0; i < kBufBytes / 4; i++) if (vram_rd(bMem + 4u * i) != 0xA5A5A5A5u) { snprintf(why, (size_t)whyMax, "%s: a 64 KiB fill is wrong at dword %u (reads 0x%08x)", e->name, (unsigned)i, (unsigned)vram_rd(bMem + 4u * i)); return false; }
    return true;
}

/* ================================================================================================================================
 * Rung 4: SDMA 0 */

static bool rung_sdma(char* why, int whyMax) {
    PolarisFw f = {0};
    if (!PolarisFw_Load(G.c.chip, kPolarisFwSDMA, &f)) { snprintf(why, (size_t)whyMax, "the SDMA microcode did not load"); return false; }
    wr(mmSDMA0_GFX_RB_CNTL, rd(mmSDMA0_GFX_RB_CNTL) & ~1u);                  /* ring and IB off, engine halted */
    wr(mmSDMA0_GFX_IB_CNTL, rd(mmSDMA0_GFX_IB_CNTL) & ~1u);
    wr(mmSDMA0_F32_CNTL, 1);
    load_dwords(&f, mmSDMA0_UCODE_ADDR, mmSDMA0_UCODE_DATA);
    PolarisFw_Free(&f);
    uint64_t ring = G.mc + kSdmaRing, wbq = G.mc + kWb + 4;
    uint32_t cntl = rd(mmSDMA0_GFX_RB_CNTL) & ~0x3Eu;
    cntl |= 14u << 1;                                                         /* 2^14 dwords = 64 KiB */
    wr(mmSDMA0_GFX_RB_CNTL, cntl);
    wr(mmSDMA0_GFX_RB_RPTR, 0); wr(mmSDMA0_GFX_RB_WPTR, 0); wr(mmSDMA0_GFX_IB_RPTR, 0); wr(mmSDMA0_GFX_IB_OFFSET, 0);
    wr(mmSDMA0_GFX_RB_RPTR_ADDR_HI, (uint32_t)(wbq >> 32)); wr(mmSDMA0_GFX_RB_RPTR_ADDR_LO, (uint32_t)wbq & ~3u);
    cntl |= 0x1000;                                                           /* RPTR_WRITEBACK_ENABLE */
    wr(mmSDMA0_GFX_RB_BASE, (uint32_t)(ring >> 8)); wr(mmSDMA0_GFX_RB_BASE_HI, (uint32_t)(ring >> 40));
    G.sdmaWptr = 0;
    wr(mmSDMA0_GFX_RB_WPTR, 0);
    wr(mmSDMA0_GFX_DOORBELL, rd(mmSDMA0_GFX_DOORBELL) & ~(1u << 28));        /* ENABLE off: the write pointer is a register here */
    cntl |= 1;
    wr(mmSDMA0_GFX_RB_CNTL, cntl);
    wr(mmSDMA0_GFX_IB_CNTL, rd(mmSDMA0_GFX_IB_CNTL) | 1);
    wr(mmSDMA0_F32_CNTL, 0);                                                  /* un-halt */
    Polaris_UDelay(50);
    return run_checks(&kSdma, G.arena + kBufA, G.mc + kBufA, G.arena + kBufB, G.mc + kBufB, why, whyMax);
}

/* ================================================================================================================================
 * Rung 5: the page table */

static bool rung_gart(const Engine* e, char* why, int whyMax) {
    uint64_t fbTop = G.c.fbBase + G.c.vramBytes;
    G.gartVa = (fbTop + 0x0FFFFFFFull) & ~0x0FFFFFFFull;                       /* the next 256 MiB boundary above VRAM */
    G.sysRaw = (uint8_t*)NewPtrClear(kBufBytes + 4096);
    if (!G.sysRaw) { snprintf(why, (size_t)whyMax, "no system memory for the test buffer"); return false; }
    G.sys = (uint8_t*)(((uintptr_t)G.sysRaw + 4095) & ~(uintptr_t)4095);
    uint64_t phys = (uint64_t)(uintptr_t)G.sys;                                /* the kernel maps memory one to one */
    volatile uint64_t* pt = (volatile uint64_t*)(G.arena + kGartTable);
    for (uint32_t i = 0; i < kGartPages; i++) pt[i] = 0;
    for (uint32_t i = 0; i < kBufBytes / 4096; i++) pt[i] = ((phys + 4096ull * i) & 0xFFFFFFFFFFFFF000ull) | 1 | 2 | 4 | 0x10 | 0x20 | 0x40;   /* valid, system, snooped, x, r, w */
    flush_range(G.arena + kGartTable, kBufBytes / 4096 * 8);
    hdp_flush();
    (void)vram_rd(G.arena + kGartTable);
    wr_set(mmMC_VM_MX_L1_TLB_CNTL, 0x7F, 0x1 | 0x2 | (3u << 3) | 0x40);      /* L1 TLB, fragments, system access mode 3, advanced driver model */
    wr_set(mmVM_L2_CNTL, 0x7FFFFFFF, 0x1 | 0x2 | 0x200 | 0x400 | (7u << 15) | (1u << 19) | 0x800);
    wr_set(mmVM_L2_CNTL2, 0, 0x3);                                            /* flush the L1 TLBs and the L2 cache */
    wr_set(mmVM_L2_CNTL3, 0x1FFFFF, (1u << 20) | 9u | (9u << 15));
    wr_set(mmVM_L2_CNTL4, 0x3FFFF, 0);
    wr(mmVM_CONTEXT0_PAGE_TABLE_START_ADDR, (uint32_t)(G.gartVa >> 12));
    wr(mmVM_CONTEXT0_PAGE_TABLE_END_ADDR, (uint32_t)((G.gartVa + kGartBytes - 1) >> 12));
    wr(mmVM_CONTEXT0_PAGE_TABLE_BASE_ADDR, (uint32_t)((G.mc + kGartTable) >> 12));
    wr(mmVM_CONTEXT0_PROTECTION_FAULT_DEFAULT_ADDR, (uint32_t)((G.mc + kDummy) >> 12));
    wr(mmVM_CONTEXT0_CNTL2, 0);
    wr_set(mmVM_CONTEXT0_CNTL, 0x7, 0x1 | 0x10);                              /* enabled, flat table, range faults default to the dummy page */
    wr(mmVM_INVALIDATE_REQUEST, 1);
    Polaris_UDelay(100);
    /* VRAM must still work, then the window */
    if (!e->write(G.mc + kBufB + 0x80, 0x600DF00Du) || vram_rd(G.arena + kBufB + 0x80) != 0x600DF00Du) { snprintf(why, (size_t)whyMax, "%s: a VRAM write no longer arrives with the page table on", e->name); return false; }
    flush_range(G.sys, kBufBytes);
    if (!e->write(G.gartVa + 0x10, 0xFEEDF00Du)) { snprintf(why, (size_t)whyMax, "%s: a write through the page table did not finish", e->name); return false; }
    flush_range(G.sys, kBufBytes);
    uint32_t got = *(const volatile uint32_t*)(G.sys + 0x10);
    if (got != 0xFEEDF00Du) { snprintf(why, (size_t)whyMax, "%s: a write through the page table is not in system memory (reads 0x%08x)", e->name, (unsigned)got); return false; }
    for (uint32_t i = 0; i < kBufBytes / 4; i++) vram_wr(G.arena + kBufA + 4u * i, 0x22220000u + i);
    hdp_flush();
    if (!e->copy(G.mc + kBufA, G.gartVa, kBufBytes)) { snprintf(why, (size_t)whyMax, "%s: a copy into system memory did not finish", e->name); return false; }
    flush_range(G.sys, kBufBytes);
    for (uint32_t i = 0; i < kBufBytes / 4; i++) {
        uint32_t v = ((const volatile uint32_t*)G.sys)[i];
        if (v != 0x22220000u + i) { snprintf(why, (size_t)whyMax, "%s: a 64 KiB copy into system memory is wrong at dword %u (reads 0x%08x)", e->name, (unsigned)i, (unsigned)v); return false; }
    }
    return true;
}

/* ================================================================================================================================
 * Rung 6: a compiled shader. gcn.c turns a SPIR-V compute shader (tests/gcn/k1.comp: dst[i] = fma(src[i], 3, i) + (src[i] > 2 ? 0.5 : -1),
 * guarded by i < n) into GCN code; the command processor runs it over 1000 elements and the results are checked, element by element,
 * against the same sum done in integers. The elements past n must be untouched: that is the guard. */

#define kCsNumThreadX 0x2E07
#define kCsPgmLo      0x2E0C
#define kCsPgmRsrc1   0x2E12
#define kCsResLimits  0x2E15
#define kCsUserData0  0x2E40

static void sh_regs(uint32_t reg, const uint32_t* v, uint32_t n) {
    cp_put(PACKET3(kOpSetShReg, n)); cp_put(reg - kShStart);
    for (uint32_t i = 0; i < n; i++) cp_put(v[i]);
}

static uint32_t float_bits_of_half(int32_t twice) {            /* the float twice/2 (|twice| < 2^23) as bits */
    if (twice == 0) return 0;
    uint32_t sign = twice < 0 ? 0x80000000u : 0, a = (uint32_t)(twice < 0 ? -twice : twice), e = 31;
    while (!(a & (1u << e))) e--;
    uint32_t mant = (a << (23 - e)) & 0x7FFFFF;
    return sign | ((127 + e - 1) << 23) | mant;
}

static bool rung_compute(char* why, int whyMax) {
    static uint32_t code[1024];
    GcnShader sh;
    char err[160];
    if (!Gcn_CompileSpirv(kTestSpv, (uint32_t)(sizeof kTestSpv / 4), code, 1024, &sh, err, sizeof err)) { snprintf(why, (size_t)whyMax, "the shader did not compile: %s", err); return false; }
    { char b[120]; snprintf(b, sizeof b, "shader compiled: %u dwords, %u vgprs, %u sgprs, groups of %u", (unsigned)sh.codeDwords, (unsigned)sh.vgprs, (unsigned)sh.sgprs, (unsigned)sh.localSize[0]); logf("", b); }
    for (uint32_t i = 0; i < sh.codeDwords; i++) vram_wr(G.arena + kShader + 4u * i, code[i]);
    /* the data: n, then x = i % 5 as a float; the output buffer starts as a marker */
    static const uint32_t xf[5] = { 0x00000000, 0x3F800000, 0x40000000, 0x40400000, 0x40800000 };
    const uint32_t n = 1000, outWords = 1024;
    vram_wr(G.arena + kBufA, n);
    for (uint32_t i = 0; i < n; i++) vram_wr(G.arena + kBufA + 4u * (1 + i), xf[i % 5]);
    for (uint32_t i = 0; i < outWords; i++) vram_wr(G.arena + kBufB + 4u * i, 0xDEADC0DEu);
    hdp_flush();
    /* VMID 0's shader memory setup, then the dispatch */
    wr(mmSRBM_GFX_CNTL, 0);
    wr(mmSH_MEM_CONFIG, (3u << 3) | (3u << 5) | (3u << 8));        /* unaligned access allowed; uncached default and APE1 types */
    wr(mmSH_MEM_APE1_BASE, 1); wr(mmSH_MEM_APE1_LIMIT, 0); wr(mmSH_MEM_BASES, 0);
    uint32_t desc[16];
    memset(desc, 0, sizeof desc);
    uint64_t a = G.mc + kBufA, b = G.mc + kBufB;
    desc[0] = (uint32_t)a; desc[1] = (uint32_t)(a >> 32) & 0xFFFF; desc[2] = kBufBytes; desc[3] = 0x27FAC;
    desc[4] = (uint32_t)b; desc[5] = (uint32_t)(b >> 32) & 0xFFFF; desc[6] = kBufBytes; desc[7] = 0x27FAC;
    uint64_t pgm = (G.mc + kShader) >> 8;
    uint32_t threads[3] = { sh.localSize[0], sh.localSize[1], sh.localSize[2] };
    uint32_t pgmv[2] = { (uint32_t)pgm, (uint32_t)(pgm >> 32) };
    uint32_t rsrc[2] = { ((sh.vgprs + 3) / 4 - 1) | (((sh.sgprs + 7) / 8 - 1) << 6) | (0xC0u << 12) | (1u << 21), (16u << 1) | (7u << 7) | (2u << 11) };
    uint32_t lim[6] = { 0x1000000, 0xFFFFFFFF, 0xFFFFFFFF, 0, 0xFFFFFFFF, 0xFFFFFFFF };      /* limits, SE0, SE1, TMPRING, SE2, SE3 */
    cp_put(PACKET3(kOpSurfaceSync, 3));                              /* shader caches and L2 invalidated: the code and data are new */
    cp_put((1u << 22) | (1u << 23) | (1u << 27) | (1u << 29) | (1u << 18)); cp_put(0xFFFFFFFF); cp_put(0); cp_put(10);
    sh_regs(kCsNumThreadX, threads, 3);
    sh_regs(kCsPgmLo, pgmv, 2);
    sh_regs(kCsPgmRsrc1, rsrc, 2);
    sh_regs(kCsResLimits, lim, 6);
    sh_regs(kCsUserData0, desc, 16);
    cp_put(PACKET3(kOpDispatchDirect, 3)); cp_put((n + sh.localSize[0] - 1) / sh.localSize[0]); cp_put(1); cp_put(1); cp_put(1);
    cp_put(PACKET3(kOpEventWrite, 0)); cp_put(7u | (4u << 8));       /* CS_PARTIAL_FLUSH: wait for the waves */
    if (!cp_finish()) { snprintf(why, (size_t)whyMax, "the dispatch did not complete (CP_RB0_RPTR 0x%x, GRBM_STATUS 0x%08x)", (unsigned)rd(mmCP_RB0_RPTR), (unsigned)rd(0x2004)); return false; }
    for (uint32_t i = 0; i < outWords; i++) {
        uint32_t got = vram_rd(G.arena + kBufB + 4u * i), want;
        if (i < n) { uint32_t x = i % 5; want = float_bits_of_half((int32_t)(2 * (3 * x + i)) + (x > 2 ? 1 : -2)); }
        else want = 0xDEADC0DEu;
        if (got != want) { snprintf(why, (size_t)whyMax, "element %u is 0x%08x, expected 0x%08x%s", (unsigned)i, (unsigned)got, (unsigned)want, i >= n ? " (past n: the guard failed)" : ""); return false; }
    }
    return true;
}

/* ================================================================================================================================
 * The ladder */

bool Polaris_GfxStart(const PolarisCard* card) {
    memset(&G, 0, sizeof G);
    G.c = *card;
    char why[300], b[300];
    uint64_t base = (G.c.freeOff + 0xFFFFFull) & ~0xFFFFFull;
    if (base + kArenaBytes > G.c.barBytes || base + kArenaBytes > G.c.vramBytes) { logf("", "no room in the VRAM aperture for the engines' memory; engines left off"); return false; }
    G.arena = Polaris_MapVram(base, kArenaBytes);
    G.mc = G.c.fbBase + base;
    if (!G.arena) { logf("", "the engines' memory could not be mapped; engines left off"); return false; }
    memset(G.arena, 0, kArenaBytes);
    snprintf(b, sizeof b, "arena: 1 MiB of VRAM at offset 0x%llx (GPU address 0x%llx); FB_LOCATION 0x%08x, system aperture 0x%x..0x%x", (unsigned long long)base,
             (unsigned long long)G.mc, (unsigned)rd(mmMC_VM_FB_LOCATION), (unsigned)rd(mmMC_VM_SYSTEM_APERTURE_LOW_ADDR), (unsigned)rd(mmMC_VM_SYSTEM_APERTURE_HIGH_ADDR));
    logf("", b);
    DiagLog_FlushNow();

    /* 2, 3: the gfx engine through its ring */
    why[0] = 0;
    if (rung_gfx(why, sizeof why)) {
        for (int pass = 0; pass < 2 && !G.cpOk; pass++) {
            g_dmaSel = pass == 0 ? 3u : 0u;
            why[0] = 0;
            if (run_checks(&kCp, G.arena + kBufA, G.mc + kBufA, G.arena + kBufB, G.mc + kBufB, why, sizeof why)) G.cpOk = true;
            else { snprintf(b, sizeof b, "packets (DMA_DATA address select %u): %s", (unsigned)g_dmaSel, why); logf("", b); }
        }
        if (G.cpOk) { snprintf(b, sizeof b, "the command processor runs: ring test, write, 64 KiB copy and fill all correct (DMA_DATA select %u)", (unsigned)g_dmaSel); logf("", b); }
    } else { snprintf(b, sizeof b, "gfx engine: %s", why); logf("", b); }
    DiagLog_FlushNow();

    /* 4: SDMA, whatever happened above */
    why[0] = 0;
    if (rung_sdma(why, sizeof why)) { G.sdmaOk = true; logf("", "SDMA 0 runs: write, 64 KiB copy and fill all correct"); }
    else { snprintf(b, sizeof b, "SDMA 0: %s", why); logf("", b); }
    DiagLog_FlushNow();

    /* 5: the page table, tested through the engine that works (the command processor first) */
    const Engine* e = G.cpOk ? &kCp : G.sdmaOk ? &kSdma : 0;
    if (!e) { logf("", "no engine works; page table left off"); return false; }
    why[0] = 0;
    if (rung_gart(e, why, sizeof why)) {
        snprintf(b, sizeof b, "page table: a 64 MiB window at GPU address 0x%llx maps system memory; a write and a 64 KiB copy through it are correct (%s)", (unsigned long long)G.gartVa, e->name);
        logf("", b);
    } else { snprintf(b, sizeof b, "page table: %s", why); logf("", b); }
    DiagLog_FlushNow();

    /* 6: a compiled shader, on the command processor */
    if (G.cpOk) {
        why[0] = 0;
        if (rung_compute(why, sizeof why)) logf("", "a SPIR-V shader compiled to GCN runs on the compute units: 1000 elements correct, the guard held");
        else { snprintf(b, sizeof b, "shader: %s", why); logf("", b); }
        DiagLog_FlushNow();
    }
    return G.cpOk || G.sdmaOk;
}

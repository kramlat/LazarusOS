/* virtio_snd.c - x86_64 virtio-sound (PCI 0x1AF4:0x1059): PCM output, on the shared virtio transport.
 * Queues: 0 control, 1 event, 2 tx (playback), 3 rx (capture). Output is 16-bit stereo at 44.1 kHz. */
#include "virtio_pci.h"
#include "Platform/x86_64/virtio_snd.h"
#include "Platform/include/serial.h"
#include "MemoryMgr/PhysicalPages.h"
#include <stdint.h>
#include <string.h>

enum { R_PCM_INFO = 0x0100, R_PCM_SET_PARAMS, R_PCM_PREPARE, R_PCM_RELEASE, R_PCM_START, R_PCM_STOP };
#define S_OK 0x8000
#define PERIOD 4096                          /* bytes per tx message */
#define SLOTS  16

static VDev g_dev; static VQueue g_q[4];
static uint8_t* cbuf;                        /* control request @0, response @2048 */
static uint8_t* txHdr;                       /* per slot: stream id @0, status @8 (16 bytes each) */
static uint8_t* txPcm;                       /* SLOTS pages of sample data */
static uint32_t g_stream; static int g_ok, g_started;

static uint32_t ctl(uint32_t len, uint32_t rlen) {
    VBuf b[2] = { { (uint64_t)(uintptr_t)cbuf, len, 0 }, { (uint64_t)(uintptr_t)cbuf + 2048, rlen, 1 } };
    *(volatile uint32_t*)(cbuf + 2048) = 0;
    if (!VQ_Submit(&g_q[0], b, 2)) return 0;
    return *(volatile uint32_t*)(cbuf + 2048);
}
static void req(uint32_t code, uint32_t stream) { uint32_t* r = (uint32_t*)cbuf; memset(cbuf, 0, 64); r[0] = code; r[1] = stream; }

int VirtioSnd_Probe(void) {
    if (!VDev_Find(&g_dev, 0x1059)) { serial_puts("virtio-snd: none\n"); return 0; }
    if (!VDev_Begin(&g_dev)) { serial_puts("virtio-snd: features refused\n"); return 0; }
    for (int i = 0; i < 4; i++) if (!VQ_Setup(&g_dev, &g_q[i], (uint16_t)i)) { serial_puts("virtio-snd: queue setup failed\n"); return 0; }
    cbuf = (uint8_t*)(uintptr_t)PhysPages_Alloc(1);
    txHdr = (uint8_t*)(uintptr_t)PhysPages_Alloc(1);
    txPcm = (uint8_t*)(uintptr_t)PhysPages_Alloc(SLOTS);
    if (!cbuf || !txHdr || !txPcm) return 0;
    VDev_Ready(&g_dev);
    uint32_t streams = g_dev.device ? *(volatile uint32_t*)(g_dev.device + 4) : 0;
    /* find the first output stream: PCM_INFO {code, start_id, count, size}; reply {status, infos[32 B]} */
    int found = 0;
    for (uint32_t s = 0; s < streams && s < 8 && !found; s++) {
        uint32_t* r = (uint32_t*)cbuf; memset(cbuf, 0, 64); r[0] = R_PCM_INFO; r[1] = s; r[2] = 1; r[3] = 32;
        if (ctl(16, 4 + 32) != S_OK) continue;
        uint8_t* info = cbuf + 2048 + 4;
        if (info[24] == 0 /* output */) { g_stream = s; found = 1; }
    }
    if (!found) { serial_puts("virtio-snd: no output stream\n"); return 0; }
    /* SET_PARAMS {code, stream, buffer_bytes, period_bytes, features, channels(u8), format(u8), rate(u8), pad} */
    { uint32_t* r = (uint32_t*)cbuf; memset(cbuf, 0, 64); r[0] = R_PCM_SET_PARAMS; r[1] = g_stream; r[2] = PERIOD * 4; r[3] = PERIOD; r[4] = 0;
      cbuf[20] = 2; cbuf[21] = 5 /* S16 */; cbuf[22] = 6 /* 44100 */;
      if (ctl(24, 4) != S_OK) { serial_puts("virtio-snd: set params refused\n"); return 0; } }
    req(R_PCM_PREPARE, g_stream); if (ctl(8, 4) != S_OK) { serial_puts("virtio-snd: prepare failed\n"); return 0; }
    g_ok = 1;
    serial_puts("virtio-snd: up\n");
    return 1;
}

int VirtioSnd_Ready(void) { return g_ok; }

/* Queue `bytes` of 16-bit stereo 44.1 kHz samples for playback; blocks only while all slots are in flight. */
int VirtioSnd_Play(const void* pcm, uint32_t bytes) {
    if (!g_ok) return -1;
    if (!g_started) { req(R_PCM_START, g_stream); if (ctl(8, 4) != S_OK) return -1; g_started = 1; }
    const uint8_t* p = pcm;
    while (bytes) {
        uint32_t n = bytes > PERIOD ? PERIOD : bytes;
        int slot = -1;
        for (uint32_t spin = 0; spin < 200000000 && slot < 0; spin++) {
            VQ_Poll(&g_q[2]);
            for (int i = 0; i < SLOTS; i++) if (!g_q[2].busy[i]) { slot = i; break; }
        }
        if (slot < 0) return -1;
        uint8_t* h = txHdr + slot * 16; uint8_t* d = txPcm + (uint64_t)slot * 4096;
        *(uint32_t*)h = g_stream; memcpy(d, p, n); *(volatile uint64_t*)(h + 8) = 0;
        VBuf b[3] = { { (uint64_t)(uintptr_t)h, 4, 0 }, { (uint64_t)(uintptr_t)d, n, 0 }, { (uint64_t)(uintptr_t)h + 8, 8, 1 } };
        /* VQ_Post picks its own slot; keep ours equal by using it only for the buffers' storage */
        int s2 = VQ_Post(&g_q[2], b, 3);
        if (s2 < 0) return -1;
        p += n; bytes -= n;
    }
    return 0;
}

/* Wait until everything queued has been played (the loader's chime must finish before the kernel resets the device). */
void VirtioSnd_Drain(void) {
    for (uint32_t spin = 0; spin < 400000000; spin++) {
        VQ_Poll(&g_q[2]);
        int idle = 1; for (int i = 0; i < SLOTS; i++) if (g_q[2].busy[i]) idle = 0;
        if (idle) break;
    }
}

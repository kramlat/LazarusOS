/* hda.c - Intel High Definition Audio (also AMD/ATI/Nvidia/Realtek-codec boards: the controller is standard).
 *
 * Bring-up: reset the link, find the codecs, then walk every codec's widget graph generically (no per-codec tables):
 * for each output pin (line out, speaker, headphone) find a path back to an audio-output converter through mixers and
 * selectors, power the path up, unmute its amplifiers, enable the pin, and give the converters one stream tag.
 * Playback is one output stream, 16-bit stereo 48 kHz, from a cyclic buffer the stream runs over. Polling only. */
#include "Platform/x86_64/hda.h"
#include "Platform/x86_64/mmio.h"
#include "pci.h"
#include "dma.h"
#include <stdint.h>
#include <stdarg.h>
#include <string.h>

/* Written for both the kernel and the EFI loader: no libc printf, no ROM calls. serial_puts is the host's log. */
void serial_puts(const char* s);
static void outb_(uint16_t port, uint8_t v) { __asm__ volatile("outb %0, %1" : : "a"(v), "Nd"(port)); }
static void hlog(const char* fmt, ...) {
    char b[200]; int n = 0; va_list ap; va_start(ap, fmt);
    for (; *fmt && n < 190; fmt++) {
        if (*fmt != '%') { b[n++] = *fmt; continue; }
        fmt++; int zero = 0, w = 0;
        if (*fmt == '0') { zero = 1; fmt++; }
        while (*fmt >= '0' && *fmt <= '9') w = w * 10 + (*fmt++ - '0');
        if (*fmt == 'd' || *fmt == 'x') {
            uint32_t v = va_arg(ap, uint32_t); char t[12]; int k = 0; uint32_t base = *fmt == 'd' ? 10 : 16;
            if (*fmt == 'd' && (int32_t)v < 0) { b[n++] = '-'; v = (uint32_t)(-(int32_t)v); }
            do { t[k++] = "0123456789abcdef"[v % base]; v /= base; } while (v && k < 11);
            while (k < w && n < 190) { b[n++] = zero ? '0' : ' '; w--; }
            while (k && n < 190) b[n++] = t[--k];
        } else if (*fmt == 's') { const char* q = va_arg(ap, const char*); while (*q && n < 190) b[n++] = *q++; }
        else if (*fmt == '%') b[n++] = '%';
    }
    va_end(ap); b[n] = 0; serial_puts(b);
}

#define R_GCAP 0x00
#define R_GCTL 0x08
#define R_STATESTS 0x0E
#define R_CORBLBASE 0x40
#define R_CORBUBASE 0x44
#define R_CORBWP 0x48
#define R_CORBRP 0x4A
#define R_CORBCTL 0x4C
#define R_CORBSIZE 0x4E
#define R_RIRBLBASE 0x50
#define R_RIRBUBASE 0x54
#define R_RIRBWP 0x58
#define R_RINTCNT 0x5A
#define R_RIRBCTL 0x5C
#define R_RIRBSIZE 0x5E
#define SD(base, i) ((base) + 0x80 + (i) * 0x20)

#define RING_BYTES 65536u
#define BDL_ENTRIES 4u
#define STREAM_TAG 1u
#define FMT_48K_16_STEREO 0x0011u

static volatile uint8_t* g_mmio;
static uint32_t g_corb[256] __attribute__((aligned(128)));
static uint64_t g_rirb[256] __attribute__((aligned(128)));
static struct { uint64_t addr; uint32_t len; uint32_t flags; } g_bdl[BDL_ENTRIES] __attribute__((aligned(128)));
static uint8_t g_ring[RING_BYTES] __attribute__((aligned(128)));
static int g_ok, g_codec_mask, g_sd, g_running;
static uint16_t g_wr;                       /* next ring byte to write */
static uint64_t g_written, g_played;        /* bytes handed to the ring / consumed by the stream */
static uint32_t g_last_lpib;

static uint32_t rd32(uint32_t o) { return *(volatile uint32_t*)(g_mmio + o); }
static uint16_t rd16(uint32_t o) { return *(volatile uint16_t*)(g_mmio + o); }
static void wr32(uint32_t o, uint32_t v) { *(volatile uint32_t*)(g_mmio + o) = v; }
static void wr16(uint32_t o, uint16_t v) { *(volatile uint16_t*)(g_mmio + o) = v; }
static void wr8(uint32_t o, uint8_t v)   { *(volatile uint8_t*)(g_mmio + o) = v; }

static void delay_us(uint32_t us) { for (uint32_t i = 0; i < us; i++) outb_(0x80, 0); }     /* a write to port 0x80 takes about a microsecond */

static int wait_bit(uint32_t reg, uint32_t mask, uint32_t want, uint32_t us) {
    for (uint32_t t = 0; t < us; t++) { if ((rd32(reg) & mask) == want) return 1; delay_us(1); }
    return 0;
}

/* ---- the command and response rings --------------------------------------------------------------------------------- */
static int corb_wp, rirb_rp;

static int link_reset(void) {
    wr32(R_GCTL, rd32(R_GCTL) & ~1u);
    if (!wait_bit(R_GCTL, 1, 0, 5000)) return 0;
    delay_us(200);
    wr32(R_GCTL, rd32(R_GCTL) | 1u);
    if (!wait_bit(R_GCTL, 1, 1, 5000)) return 0;
    delay_us(1500);                                  /* codecs announce themselves within about 521 us of leaving reset */
    return 1;
}

static int rings_init(void) {
    wr8(R_CORBCTL, 0); wr8(R_RIRBCTL, 0);
    wr8(R_CORBSIZE, 0x02); wr8(R_RIRBSIZE, 0x02);                         /* 256 entries each */
    memset(g_corb, 0, sizeof g_corb); memset(g_rirb, 0, sizeof g_rirb);
    wr32(R_CORBLBASE, (uint32_t)DMA(g_corb)); wr32(R_CORBUBASE, (uint32_t)(DMA(g_corb) >> 32));
    wr32(R_RIRBLBASE, (uint32_t)DMA(g_rirb)); wr32(R_RIRBUBASE, (uint32_t)(DMA(g_rirb) >> 32));
    wr16(R_CORBRP, 0x8000);                                                /* reset the read pointer: set, wait for it to read back set, clear */
    for (int t = 0; t < 1000 && !(rd16(R_CORBRP) & 0x8000); t++) delay_us(1);
    wr16(R_CORBRP, 0);
    for (int t = 0; t < 1000 && (rd16(R_CORBRP) & 0x8000); t++) delay_us(1);
    wr16(R_CORBWP, 0); corb_wp = 0;
    wr16(R_RIRBWP, 0x8000); rirb_rp = 0;
    wr16(R_RINTCNT, 255);                                                  /* we poll: never ask for an interrupt per response */
    wr8(R_CORBCTL, 0x02); wr8(R_RIRBCTL, 0x02);                           /* DMA run (no interrupts: we poll) */
    return 1;
}

/* one verb out, one response back; 0xFFFFFFFF if the codec does not answer */
static uint32_t verb(int codec, int nid, uint32_t v12, uint32_t payload8) {
    uint32_t cmd = ((uint32_t)codec << 28) | ((uint32_t)nid << 20) | (v12 << 8) | (payload8 & 0xFF);
    corb_wp = (corb_wp + 1) & 0xFF;
    ((volatile uint32_t*)g_corb)[corb_wp] = cmd;
    __asm__ volatile("" ::: "memory");
    wr16(R_CORBWP, (uint16_t)corb_wp);
    for (int t = 0; t < 5000; t++) {
        if ((rd16(R_RIRBWP) & 0xFF) != (uint32_t)rirb_rp) {
            rirb_rp = (rirb_rp + 1) & 0xFF;
            wr8(0x5D, 0x05);                                                    /* clear RIRB interrupt/overrun status */
            return (uint32_t)((volatile uint64_t*)g_rirb)[rirb_rp];
        }
        delay_us(1);
    }
    hlog("[HDA] verb 0x%08x timeout: corbwp=%d corbrp=0x%x rirbwp=0x%x rirbsts=%d rirbctl=%d\n", cmd, corb_wp, rd16(R_CORBRP), rd16(R_RIRBWP), *(volatile uint8_t*)(g_mmio + 0x5D), *(volatile uint8_t*)(g_mmio + R_RIRBCTL));
    return 0xFFFFFFFFu;
}
/* the 4-bit-verb form (amp gain, stream format): 16 bits of payload */
static void verb16(int codec, int nid, uint32_t v4, uint32_t payload16) {
    uint32_t cmd = ((uint32_t)codec << 28) | ((uint32_t)nid << 20) | (v4 << 16) | (payload16 & 0xFFFF);
    corb_wp = (corb_wp + 1) & 0xFF;
    ((volatile uint32_t*)g_corb)[corb_wp] = cmd;
    __asm__ volatile("" ::: "memory");
    wr16(R_CORBWP, (uint16_t)corb_wp);
    for (int t = 0; t < 5000; t++) {
        if ((rd16(R_RIRBWP) & 0xFF) != (uint32_t)rirb_rp) { rirb_rp = (rirb_rp + 1) & 0xFF; wr8(0x5D, 0x05); return; }
        delay_us(1);
    }
}
static uint32_t param(int c, int n, int p) { return verb(c, n, 0xF00, (uint32_t)p); }

/* ---- the widget graph ----------------------------------------------------------------------------------------------- */
enum { W_OUT = 0, W_IN = 1, W_MIX = 2, W_SEL = 3, W_PIN = 4 };
#define MAXN 128
typedef struct { uint8_t type, nconn; uint16_t conn[16]; uint32_t cap, cfg; uint8_t present; } Widget;
static Widget g_w[MAXN];
static int g_codec, g_first, g_count;
static uint32_t g_dac_used[4];

static void load_widgets(int codec, int fg) {
    uint32_t sn = param(codec, fg, 0x04);
    g_first = (int)((sn >> 16) & 0xFF); g_count = (int)(sn & 0xFF);
    if (g_first + g_count > MAXN) g_count = MAXN - g_first;
    for (int i = 0; i < g_count; i++) {
        int nid = g_first + i; Widget* w = &g_w[nid];
        memset(w, 0, sizeof *w);
        w->cap = param(codec, nid, 0x09);
        w->type = (uint8_t)((w->cap >> 20) & 0xF);
        w->present = 1;
        if (w->type == W_PIN) w->cfg = verb(codec, nid, 0xF1C, 0);
        if (w->cap & (1u << 8)) {                                          /* has a connection list */
            uint32_t len = param(codec, nid, 0x0E), n = len & 0x7F; int longf = (len >> 7) & 1;
            if (n > 16) n = 16;
            for (uint32_t k = 0; k < n; ) {
                uint32_t r = verb(codec, nid, 0xF02, k);
                if (longf) { for (int j = 0; j < 2 && k < n; j++, k++) w->conn[w->nconn++] = (uint16_t)((r >> (16 * j)) & 0xFFFF); }
                else       { for (int j = 0; j < 4 && k < n; j++, k++) w->conn[w->nconn++] = (uint16_t)((r >> (8 * j)) & 0xFF); }
            }
        }
    }
}

/* depth-first from `nid` towards a converter; path[] gets the nodes pin..converter; prefers converters not yet used */
static int find_dac(int nid, int depth, int* path, int* plen, int want_free) {
    if (depth > 6 || nid < g_first || nid >= g_first + g_count) return 0;
    Widget* w = &g_w[nid];
    path[(*plen)++] = nid;
    if (w->type == W_OUT) {
        int used = (g_dac_used[nid >> 5] >> (nid & 31)) & 1;
        if (!want_free || !used) return 1;
    } else if (w->type == W_PIN || w->type == W_MIX || w->type == W_SEL) {
        for (int i = 0; i < w->nconn; i++) if (find_dac(w->conn[i], depth + 1, path, plen, want_free)) return 1;
    }
    (*plen)--;
    return 0;
}

static void set_out_amp(int c, int nid) { uint32_t cap = param(c, nid, 0x12); verb16(c, nid, 0x3, 0xB000u | (cap & 0x7F)); }
static void set_in_amp(int c, int nid, int idx) { uint32_t cap = param(c, nid, 0x0D); verb16(c, nid, 0x3, 0x7000u | ((uint32_t)idx << 8) | (cap & 0x7F)); }

static int configure_path(int c, const int* path, int len, int isHp) {
    for (int i = 0; i < len; i++) {                                         /* pin = path[0] ... converter = path[len-1] */
        int nid = path[i]; Widget* w = &g_w[nid];
        verb(c, nid, 0x705, 0);                                             /* D0 */
        if (w->cap & (1u << 2)) set_out_amp(c, nid);                        /* output amp present: unmute */
        if (i + 1 < len) {                                                  /* which input leads towards the converter */
            int idx = 0; for (int k = 0; k < w->nconn; k++) if (w->conn[k] == path[i + 1]) { idx = k; break; }
            if (w->nconn > 1 && w->type != W_MIX) verb(c, nid, 0x701, (uint32_t)idx);
            if (w->cap & (1u << 1)) set_in_amp(c, nid, idx);                /* input amp present: unmute that input */
        }
    }
    int pin = path[0], dac = path[len - 1];
    verb(c, pin, 0x707, isHp ? 0xC0u : 0x40u);                              /* pin control: output enable (+ headphone amp) */
    if (param(c, pin, 0x0C) & (1u << 16)) verb(c, pin, 0x70C, 2);           /* EAPD on */
    verb16(c, dac, 0x2, FMT_48K_16_STEREO);
    verb(c, dac, 0x706, (STREAM_TAG << 4) | 0);
    g_dac_used[dac >> 5] |= 1u << (dac & 31);
    hlog("[HDA] codec %d: pin 0x%02x -> converter 0x%02x (%d nodes)\n", c, pin, dac, len);
    return 1;
}

static int setup_codec(int c) {
    uint32_t vend = param(c, 0, 0x00);
    if (vend == 0xFFFFFFFFu) return 0;
    hlog("[HDA] codec %d vendor/device 0x%08x\n", c, vend);
    uint32_t sn = param(c, 0, 0x04); int fgs = (int)((sn >> 16) & 0xFF), nfg = (int)(sn & 0xFF);
    int outputs = 0;
    hlog("[HDA] root sub-nodes start %d count %d\n", fgs, nfg);
    for (int f = 0; f < nfg; f++) {
        int fg = fgs + f;
        hlog("[HDA] fg %d type 0x%x\n", fg, param(c, fg, 0x05));
        if ((param(c, fg, 0x05) & 0xFF) != 1) continue;                    /* audio function group only */
        verb(c, fg, 0x705, 0);
        delay_us(1000);
        load_widgets(c, fg);
        for (int i = 0; i < g_count; i++) { int nid = g_first + i; Widget* w = &g_w[nid];
            hlog("[HDA]   nid 0x%02x type %d cap 0x%08x%s", nid, w->type, w->cap, w->type == W_PIN ? "" : "\n");
            if (w->type == W_PIN) hlog(" cfg 0x%08x pincap 0x%08x\n", w->cfg, param(c, nid, 0x0C)); }
        memset(g_dac_used, 0, sizeof g_dac_used);
        for (int pass = 0; pass < 3; pass++) {                              /* line out, speaker, headphone */
            static const int want[3] = { 0, 1, 2 };
            for (int i = 0; i < g_count; i++) {
                int nid = g_first + i; Widget* w = &g_w[nid];
                if (w->type != W_PIN) continue;
                uint32_t conn = (w->cfg >> 30) & 3, dev = (w->cfg >> 20) & 0xF;
                if (conn == 1 || dev != (uint32_t)want[pass]) continue;     /* 1 = no physical connection */
                if (!(param(c, nid, 0x0C) & (1u << 4))) continue;           /* pin cannot output */
                int path[8], plen = 0;
                if (!find_dac(nid, 0, path, &plen, 1)) { plen = 0; if (!find_dac(nid, 0, path, &plen, 0)) continue; }
                configure_path(c, path, plen, dev == 2);
                outputs++;
            }
        }
    }
    return outputs;
}

/* ---- the output stream ---------------------------------------------------------------------------------------------- */
static int stream_init(uint32_t gcap) {
    int iss = (int)((gcap >> 8) & 0xF), oss = (int)((gcap >> 12) & 0xF);
    if (!oss) return 0;
    g_sd = iss;                                                              /* the first output stream descriptor */
    uint32_t sd = SD(0, g_sd);
    wr32(sd + 0x00, rd32(sd + 0x00) | 1u);                                   /* stream reset */
    wait_bit(sd + 0x00, 1, 1, 1000);
    wr32(sd + 0x00, rd32(sd + 0x00) & ~1u);
    wait_bit(sd + 0x00, 1, 0, 1000);
    for (uint32_t i = 0; i < BDL_ENTRIES; i++) {
        g_bdl[i].addr = DMA(g_ring + i * (RING_BYTES / BDL_ENTRIES));
        g_bdl[i].len = RING_BYTES / BDL_ENTRIES; g_bdl[i].flags = 0;
    }
    wr32(sd + 0x18, (uint32_t)DMA(g_bdl)); wr32(sd + 0x1C, (uint32_t)(DMA(g_bdl) >> 32));
    wr32(sd + 0x08, RING_BYTES);
    wr16(sd + 0x0C, (uint16_t)(BDL_ENTRIES - 1));
    wr16(sd + 0x12, FMT_48K_16_STEREO);
    wr32(sd + 0x00, (rd32(sd + 0x00) & 0x000FFFFFu) | (STREAM_TAG << 20));   /* stream tag */
    return 1;
}

static void stream_start(void) {
    uint32_t sd = SD(0, g_sd);
    wr32(sd + 0x00, rd32(sd + 0x00) | 2u);                                   /* RUN */
    g_running = 1; g_last_lpib = 0;
}
static void stream_stop(void) {
    uint32_t sd = SD(0, g_sd);
    wr32(sd + 0x00, rd32(sd + 0x00) & ~2u);
    g_running = 0;
    wr32(sd + 0x04, 0);
    g_wr = 0; g_written = 0; g_played = 0; g_last_lpib = 0;
    memset(g_ring, 0, sizeof g_ring);
}
static void account(void) {
    if (!g_running) return;
    uint32_t lpib = rd32(SD(0, g_sd) + 0x04);
    g_played += (lpib + RING_BYTES - g_last_lpib) % RING_BYTES;
    g_last_lpib = lpib;
}

/* ---- the public side ------------------------------------------------------------------------------------------------ */
int Hda_Probe(void) {
    static pci_device_t devs[PCI_MAX_SCAN];                                          /* static: too big for the loader's stack */
    int n = pci_scan(devs, PCI_MAX_SCAN); if (n > PCI_MAX_SCAN) n = PCI_MAX_SCAN;
    for (int i = 0; i < n; i++) {
        if (devs[i].class_code != 0x04 || devs[i].subclass != 0x03) continue;
        uint32_t cmd = pci_read_config_dword(devs[i].bus, devs[i].slot, devs[i].func, 0x04);
        pci_write_config_dword(devs[i].bus, devs[i].slot, devs[i].func, 0x04, cmd | 6u);
        uint64_t phys = devs[i].bar_addrs[0];
        if (((devs[i].bars[0] >> 1) & 3) == 2) phys |= (uint64_t)devs[i].bar_addrs[1] << 32;
        g_mmio = Mmio_Map(phys, 0x4000);
        if (!g_mmio) continue;
        hlog("[HDA] controller %02x:%02x.%x %04x:%04x\n", devs[i].bus, devs[i].slot, devs[i].func, devs[i].vendor_id, devs[i].device_id);
        if (!link_reset()) { serial_puts("[HDA] link reset failed\n"); continue; }
        uint32_t gcap = rd16(R_GCAP);
        g_codec_mask = rd16(R_STATESTS) & 0x7FFF;
        if (!g_codec_mask) { serial_puts("[HDA] no codecs\n"); continue; }
        rings_init();
        int outs = 0;
        for (int c = 0; c < 15; c++) if (g_codec_mask & (1 << c)) { g_codec = c; outs += setup_codec(c); }
        if (!outs) { serial_puts("[HDA] no analog output on this controller\n"); continue; }
        if (!stream_init(gcap)) continue;
        g_ok = 1;
        hlog("[HDA] ready: %d output path(s)\n", outs);
        return 1;
    }
    serial_puts("[HDA] none\n");
    return 0;
}

int Hda_Ready(void) { return g_ok; }

int Hda_Play(const void* pcm, uint32_t bytes) {
    if (!g_ok) return -1;
    const uint8_t* p = pcm;
    while (bytes) {
        account();
        uint32_t used = (uint32_t)(g_written - g_played);
        if (used >= RING_BYTES - 4096) {                                       /* full: make sure it is running, then wait for space */
            if (!g_running) stream_start();
            delay_us(500);
            continue;
        }
        uint32_t room = RING_BYTES - 4096 - used, n = bytes < room ? bytes : room;
        uint32_t first = RING_BYTES - g_wr; if (n < first) first = n;
        memcpy(g_ring + g_wr, p, first);
        if (n > first) memcpy(g_ring, p + first, n - first);
        g_wr = (uint16_t)((g_wr + n) % RING_BYTES);
        g_written += n; p += n; bytes -= n;
        if (!g_running && g_written >= RING_BYTES / 2) stream_start();
    }
    return 0;
}

void Hda_Drain(void) {
    if (!g_ok) return;
    if (!g_running && g_written) stream_start();
    for (uint32_t t = 0; t < 4000000 && g_running; t++) {                        /* up to about 4 s of polling */
        account();
        if (g_played >= g_written) break;
        delay_us(1000 / 4);
    }
    delay_us(20000);
    stream_stop();
}

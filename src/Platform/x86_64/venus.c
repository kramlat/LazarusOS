/*
 * venus.c - Vulkan through the host: Venus over virtio-gpu, stage 2.
 *
 * Venus serializes Vulkan calls into command streams (VK_EXT_command_serialization: each command its VkCommandTypeEXT and
 * VkCommandFlagsEXT, then its parameters - scalars little-endian padded to 32 bits, size_t and handles as 64-bit, a pointer as a 64-bit
 * count followed by what it points at, a string as its size with the NUL then its characters padded to 32 bits, an output struct
 * "partial": only what the guest must say - sType, pNext, handles, the counts of other parameters) that the host's renderer (virglrenderer's vkr) executes on the host's Vulkan
 * driver. Replies come back in a reply stream in shared memory.
 *
 * Stage 2: a Venus context (CTX_CREATE with the Venus capability set), a host blob mapped into the host-visible window as the reply
 * stream, and the first calls through it - vkCreateInstance, vkEnumeratePhysicalDevices and vkGetPhysicalDeviceProperties - so the log
 * names the host's real GPU. The calls are encoded here by hand from the protocol's definitions (venus-protocol, MIT); stage 3
 * generates the encoder for every call QuickDraw and the compositor use.
 */
#include <stdint.h>
#include <string.h>
#include "Platform/x86_64/virtio_gpu.h"
#include "Platform/x86_64/venus.h"
#include "Platform/include/serial.h"
#include "stdio.h"

#define kCtxVenus        1u                 /* the context id */
#define kCapsetVenus     4u
#define kReplyResource   0x10000u           /* resource ids above the 2D scanouts' */
#define kReplySize       65536u
#define kInstanceId      1ull               /* object ids are the guest's to choose */
#define kPhysicalIdBase  2ull
#define kMaxPhysical     4u

enum {                                       /* VkCommandTypeEXT (VK_EXT_command_serialization.xml) */
    kCmdCreateInstance = 0, kCmdDestroyInstance = 1, kCmdEnumeratePhysicalDevices = 2, kCmdGetPhysicalDeviceProperties = 6,
    kCmdSetReplyCommandStreamMESA = 178, kCmdSeekReplyCommandStreamMESA = 179,
};
#define kGenerateReply   1u                  /* VK_COMMAND_GENERATE_REPLY_BIT_EXT */

/* ---- the command stream ---- */
typedef struct { uint8_t b[1984]; uint32_t n; int full; } Stream;

static void put32(Stream* s, uint32_t v) { if (s->n + 4 > sizeof s->b) { s->full = 1; return; } memcpy(s->b + s->n, &v, 4); s->n += 4; }
static void put64(Stream* s, uint64_t v) { put32(s, (uint32_t)v); put32(s, (uint32_t)(v >> 32)); }
static void putstr(Stream* s, const char* str) {                       /* a string: its size with the NUL, then the characters, padded */
    uint32_t len = (uint32_t)strlen(str) + 1, padded = (len + 3u) & ~3u;
    put64(s, len);
    if (s->n + padded > sizeof s->b) { s->full = 1; return; }
    memset(s->b + s->n, 0, padded); memcpy(s->b + s->n, str, len); s->n += padded;
}
static void command(Stream* s, uint32_t type, uint32_t flags) { put32(s, type); put32(s, flags); }

/* ---- the reply stream ---- */
typedef struct { const volatile uint8_t* p; uint32_t pos, len; int bad; } Reply;

static uint32_t get32(Reply* r) {
    if (r->pos + 4 > r->len) { r->bad = 1; return 0; }
    uint32_t v = (uint32_t)r->p[r->pos] | ((uint32_t)r->p[r->pos + 1] << 8) | ((uint32_t)r->p[r->pos + 2] << 16) | ((uint32_t)r->p[r->pos + 3] << 24);
    r->pos += 4;
    return v;
}
static uint64_t get64(Reply* r) { uint64_t lo = get32(r); return lo | ((uint64_t)get32(r) << 32); }

/* ---- the device ---- */
static int submit(const Stream* s) {                                   /* SUBMIT_3D: the stream right after the header */
    static uint8_t req[2048];
    uint32_t* q = (uint32_t*)req;
    memset(req, 0, 32);
    q[0] = 0x207; q[4] = kCtxVenus; q[6] = s->n;
    memcpy(req + 32, s->b, s->n);
    uint32_t reply[6];
    return !s->full && VirtioGpu_Command(req, 32 + s->n, reply, 24) == 0x1100;
}

static void gpu_log(const char* line) { serial_puts(line); }

static int setup(volatile uint8_t** replyMem) {
    uint32_t q[24], r[8];
    memset(q, 0, sizeof q);
    static const char name[] = "LazarusOS";
    q[0] = 0x200; q[4] = kCtxVenus; q[6] = sizeof name - 1; q[7] = kCapsetVenus;          /* CTX_CREATE, context_init: Venus */
    memcpy(q + 8, name, sizeof name - 1);
    if (VirtioGpu_Command(q, 96, r, 24) != 0x1100) { gpu_log("[GPU] Venus: the host refused a Venus context\n"); return 0; }
    memset(q, 0, sizeof q);
    q[0] = 0x10C; q[4] = kCtxVenus; q[6] = kReplyResource; q[7] = 2 /* HOST3D */; q[8] = 1 /* MAPPABLE */;   /* RESOURCE_CREATE_BLOB */
    q[12] = kReplySize;
    if (VirtioGpu_Command(q, 56, r, 24) != 0x1100) { gpu_log("[GPU] Venus: no host blob for the reply stream\n"); return 0; }
    memset(q, 0, sizeof q);
    q[0] = 0x208; q[4] = kCtxVenus; q[6] = kReplyResource;                                   /* RESOURCE_MAP_BLOB at window offset 0 */
    if (VirtioGpu_Command(q, 40, r, 32) != 0x1106) { gpu_log("[GPU] Venus: the reply stream could not be mapped\n"); return 0; }
    uint64_t wlen = 0;
    volatile uint8_t* w = VirtioGpu_HostWindow(&wlen);
    if (!w || wlen < kReplySize) { gpu_log("[GPU] Venus: no host-visible window to read replies in\n"); return 0; }
    *replyMem = w;
    Stream s = { .n = 0 };
    command(&s, kCmdSetReplyCommandStreamMESA, 0);                    /* the reply stream: the blob, from 0 */
    put64(&s, 1); put32(&s, kReplyResource); put64(&s, 0); put64(&s, kReplySize);
    if (!submit(&s)) { gpu_log("[GPU] Venus: the reply stream could not be set\n"); return 0; }
    return 1;
}

/* One call with a reply: the reply stream rewound to 0 first, so the reply is at the start of it. */
static int call(Stream* s, volatile uint8_t* replyMem, Reply* r, uint32_t expectType) {
    Stream all = { .n = 0 };
    command(&all, kCmdSeekReplyCommandStreamMESA, 0); put64(&all, 0);
    if (all.n + s->n > sizeof all.b) return 0;
    memcpy(all.b + all.n, s->b, s->n); all.n += s->n;
    for (uint32_t i = 0; i < 64; i++) replyMem[i] = 0xEE;              /* so a reply that never came is not read as one */
    if (!submit(&all)) return 0;
    /* the host may still be running the call when the submission is acknowledged (a real vkCreateInstance takes milliseconds):
     * wait for its reply to be written, about two seconds at most */
    for (uint32_t spin = 0; spin < 200000000u; spin++) {
        if (replyMem[0] != 0xEE || replyMem[1] != 0xEE || replyMem[2] != 0xEE || replyMem[3] != 0xEE) break;
        __asm__ volatile("pause");
    }
    *r = (Reply){ replyMem, 0, kReplySize, 0 };
    return get32(r) == expectType && !r->bad;
}

static void create_instance_info(Stream* s) {
    put64(s, 1);                                                        /* pCreateInfo */
    put32(s, 1); put64(s, 0); put32(s, 0);                              /* VkInstanceCreateInfo: sType, pNext, flags */
    put64(s, 1);                                                        /* pApplicationInfo */
    put32(s, 0); put64(s, 0);                                           /* VkApplicationInfo: sType, pNext */
    putstr(s, "LazarusOS"); put32(s, 1);                                /* pApplicationName, applicationVersion */
    putstr(s, "QuickDraw"); put32(s, 1);                                /* pEngineName, engineVersion */
    put32(s, (1u << 22) | (1u << 12));                                  /* apiVersion 1.1 */
    put32(s, 0); put64(s, 0);                                           /* enabledLayerCount, ppEnabledLayerNames */
    put32(s, 0); put64(s, 0);                                           /* enabledExtensionCount, ppEnabledExtensionNames */
}

static const char* device_type(int32_t t) {
    static const char* const k[] = { "other", "integrated", "discrete", "virtual", "CPU" };
    return t >= 0 && t <= 4 ? k[t] : "?";
}

void Venus_Stage2(void) {
    uint32_t f = VirtioGpu_Features();
    if (!(f & 1u) || !(f & 8u) || !(f & 16u)) return;                  /* 3D, blob resources, context init */
    volatile uint8_t* replyMem = 0;
    if (!setup(&replyMem)) return;
    char line[200];
    Reply r;
    int32_t result = -1;
    {   /* no extensions named: the Venus ones are the protocol's, not the host driver's (naming them gives EXTENSION_NOT_PRESENT) */
        Stream s = { .n = 0 };
        command(&s, kCmdCreateInstance, kGenerateReply);
        create_instance_info(&s);
        put64(&s, 0);                                                   /* pAllocator */
        put64(&s, 1); put64(&s, kInstanceId);                           /* pInstance: the id chosen here */
        if (!call(&s, replyMem, &r, kCmdCreateInstance)) { gpu_log("[GPU] Venus: no reply to vkCreateInstance\n"); return; }
        result = (int32_t)get32(&r);
        snprintf(line, sizeof line, "[GPU] Venus: vkCreateInstance on the host: result %d\n", (int)result);
        gpu_log(line);
    }
    if (result != 0) return;

    Stream s = { .n = 0 };                                              /* how many physical devices */
    command(&s, kCmdEnumeratePhysicalDevices, kGenerateReply);
    put64(&s, kInstanceId); put64(&s, 1); put32(&s, 0); put64(&s, 0);
    uint32_t count = 0;
    if (call(&s, replyMem, &r, kCmdEnumeratePhysicalDevices)) {
        result = (int32_t)get32(&r);
        if (get64(&r)) count = get32(&r);
    }
    if (count > kMaxPhysical) count = kMaxPhysical;
    snprintf(line, sizeof line, "[GPU] Venus: %u physical device(s) on the host\n", (unsigned)count);
    gpu_log(line);
    if (count) {                                                        /* and their handles, ids chosen here */
        s.n = 0;
        command(&s, kCmdEnumeratePhysicalDevices, kGenerateReply);
        put64(&s, kInstanceId); put64(&s, 1); put32(&s, count); put64(&s, count);
        for (uint32_t i = 0; i < count; i++) put64(&s, kPhysicalIdBase + i);
        if (!call(&s, replyMem, &r, kCmdEnumeratePhysicalDevices)) count = 0;
    }
    for (uint32_t i = 0; i < count; i++) {
        s.n = 0;
        command(&s, kCmdGetPhysicalDeviceProperties, kGenerateReply);
        put64(&s, kPhysicalIdBase + i);
        put64(&s, 1);                                                   /* pProperties: partial, which for a struct with no sType, pNext or
                                                                           handles is nothing at all - its fixed arrays send no sizes */
        if (!call(&s, replyMem, &r, kCmdGetPhysicalDeviceProperties) || !get64(&r)) continue;
        uint32_t api = get32(&r), driver = get32(&r), vendor = get32(&r), device = get32(&r);
        int32_t type = (int32_t)get32(&r);
        uint64_t nameLen = get64(&r);
        char name[64]; uint32_t k = 0;
        for (uint64_t c = 0; c < nameLen && c < 256 && !r.bad; c++) {
            char ch = (char)r.p[r.pos + (uint32_t)c];
            if (ch && k < sizeof name - 1) name[k++] = ch;
            if (!ch) break;
        }
        name[k] = 0;
        snprintf(line, sizeof line, "[GPU] Venus: device %u: '%s', %s, vendor 0x%04x device 0x%04x, Vulkan %u.%u.%u, driver 0x%08x\n", (unsigned)i,
                 name, device_type(type), (unsigned)vendor, (unsigned)device, (unsigned)(api >> 22), (unsigned)((api >> 12) & 0x3FF),
                 (unsigned)(api & 0xFFF), (unsigned)driver);
        gpu_log(line);
    }
    s.n = 0;                                                            /* stage 2 is a look: the instance goes again */
    command(&s, kCmdDestroyInstance, 0); put64(&s, kInstanceId); put64(&s, 0);
    submit(&s);
    gpu_log("[GPU] Venus: stage 2 done (context, reply stream, instance, physical devices)\n");
}

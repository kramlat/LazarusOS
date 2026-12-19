/*
 * venus.c - Vulkan through the host: Venus over virtio-gpu.
 *
 * Venus serializes Vulkan calls into command streams (VK_EXT_command_serialization) that the host's renderer (virglrenderer's vkr)
 * runs on the host's Vulkan driver; replies come back in a reply stream in host memory the guest maps. The encoders and decoders are
 * venus-protocol's own (MIT), cut down to the calls used here by scripts/mkvenus.pl into src/Vulkan/vn_protocol.h; this file gives
 * them what they expect of their surroundings (vn_cs_encoder / vn_cs_decoder / handle ids) and sends the streams with SUBMIT_3D.
 *
 * The Venus device (stage 4): vk_core.c enumerates the host's GPU as a second physical device, and every entry point given one of the
 * handles made here forwards to Venus_vk* below (src/Vulkan/vk_venus.h). Handles are slots of one table, so "is this Venus's" is a
 * range check; a slot's first field is the object's id, which the guest chooses and the generated code reads.
 *   - One host device serves everyone: vkCreateDevice on the Venus physical device hands out the device opened at startup (with the
 *     features QuickDraw uses), so memory made at startup - the desktop surface - can be bound to images QuickDraw makes later.
 *   - Calls without a reply (vkCmd*, destroys, submits) are batched and go with the next call that has one; calls with one rewind the
 *     reply stream and go fenced, so the device answers once the host has run them. vkWaitForFences waits on the host.
 *   - Mapped memory is the host's, exported as a mappable blob and mapped into the host-visible window: what the guest writes there
 *     the GPU reads. A host-cached memory type is used where the guest maps, so the guest's cached view and the GPU agree.
 *   - VK_EXT_external_memory_host, which QuickDraw uses to put an image over memory that already exists (the screen), is answered here:
 *     a pointer to the start of memory this driver mapped becomes that same memory again. Any other pointer is refused.
 *
 * Venus_Start also runs the stage 3 self-test: drawing on the host - clear, render pass with ClearAttachments, QuickDraw's composite
 * shaders through a real pipeline with a sampled image, a copy into mapped memory - and the pixels read back are checked.
 */
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include "assert.h"
#include "vulkan/vulkan_core.h"
#include "Vulkan/vk_venus.h"
#include "Platform/x86_64/virtio_gpu.h"
#include "Platform/x86_64/venus.h"
#include "Platform/include/serial.h"
#include "MemoryMgr/PhysicalPages.h"
#include "stdio.h"

/* ---- objects: one table, so a handle is Venus's when it points into it ---- */
typedef struct VnSlot {
    uint64_t id;                                 /* first: the generated code reads a handle's id here; 0 = free */
    uint32_t kind;
    const struct VnSlot* owner;                  /* a command buffer's pool, a descriptor set's pool */
    const struct VnSlot* of;                     /* imported memory: the memory it is */
    volatile uint8_t* map;                       /* memory: where the guest sees it, once mapped */
    uint64_t size, at;                           /* memory: its size; its place in the host-visible window */
    uint32_t type, resource;                     /* memory: its type; the blob resource it is mapped as */
} VnSlot;
enum { kPlain = 1, kMemory, kCommandBuffer, kDescriptorSet };

#define kMaxSlots 4096u
static VnSlot g_slots[kMaxSlots];
static uint32_t g_slotHint;
static uint64_t g_nextId = 1;
static bool g_badHandle;                         /* a reply named an object other than the one asked about */

bool Venus_Owns(const void* handle) {
    return (const uint8_t*)handle >= (const uint8_t*)g_slots && (const uint8_t*)handle < (const uint8_t*)(g_slots + kMaxSlots);
}

static VnSlot* new_slot(uint32_t kind, const VnSlot* owner) {   /* a guest-chosen id for an object about to be created */
    for (uint32_t n = 0; n < kMaxSlots; n++) {
        VnSlot* s = &g_slots[(g_slotHint + n) % kMaxSlots];
        if (s->id) continue;
        memset(s, 0, sizeof *s);
        s->id = g_nextId++; s->kind = kind; s->owner = owner;
        g_slotHint = (uint32_t)(s - g_slots) + 1;
        return s;
    }
    return 0;
}
static void free_slot(const void* handle) {
    if (Venus_Owns(handle)) memset(&g_slots[(const VnSlot*)handle - g_slots], 0, sizeof(VnSlot));
}
static void free_owned(const void* owner, uint32_t kind) {             /* a pool's command buffers or descriptor sets, gone with it */
    for (uint32_t i = 0; i < kMaxSlots; i++)
        if (g_slots[i].id && g_slots[i].kind == kind && g_slots[i].owner == owner) memset(&g_slots[i], 0, sizeof(VnSlot));
}
static VnSlot* slot(const void* handle) { return Venus_Owns(handle) ? &g_slots[(const VnSlot*)handle - g_slots] : 0; }

/* ---- what the generated code expects ---- */
struct vn_cs_encoder { uint8_t* buf; size_t len, cap; bool overflow; };
struct vn_cs_decoder { const volatile uint8_t* p; size_t pos, len; bool fatal; };

static inline void vn_encode(struct vn_cs_encoder* enc, size_t size, const void* data, size_t dataSize) {
    if (enc->len + size > enc->cap) { enc->overflow = true; return; }
    memcpy(enc->buf + enc->len, data, dataSize);
    memset(enc->buf + enc->len + dataSize, 0, size - dataSize);              /* padded to 32 bits */
    enc->len += size;
}
static inline void vn_cs_decoder_set_fatal(struct vn_cs_decoder* dec) { dec->fatal = true; }
static inline void vn_cs_decoder_peek(const struct vn_cs_decoder* dec, size_t size, void* data, size_t dataSize) {
    if (dec->pos + size > dec->len || dataSize > size) { memset(data, 0, dataSize); return; }
    for (size_t i = 0; i < dataSize; i++) ((uint8_t*)data)[i] = dec->p[dec->pos + i];
}
static inline void vn_decode(struct vn_cs_decoder* dec, size_t size, void* data, size_t dataSize) {
    if (dec->pos + size > dec->len || dataSize > size) { dec->fatal = true; memset(data, 0, dataSize); return; }
    vn_cs_decoder_peek(dec, size, data, dataSize);
    dec->pos += size;
}
static inline uint64_t vn_cs_handle_load_id(const void* const* handle, VkObjectType type) {
    (void)type;
    const VnSlot* o = *handle;
    return o ? o->id : 0;
}
static inline void vn_cs_handle_store_id(void** handle, uint64_t id, VkObjectType type) {
    (void)type;
    const VnSlot* o = *handle;
    if (!o || o->id != id) g_badHandle = true;
}

#include "Vulkan/vn_protocol.h"

/* ---- the transport ---- */
#define kCtxVenus        1u                 /* the context id */
#define kCapsetVenus     4u
#define kReplyResource   0x10000u           /* resource ids above the 2D scanouts' */
#define kReplySize       65536u
#define kStreamPages     16u                /* the command stream: 64 KiB */
#define kChunk           65536u             /* the host-visible window is handed out in chunks of this */
#define kMaxChunks       4096u
#define kMarker          0xEEEEEEEEu        /* in the reply stream until a reply is written over it */

static struct vn_cs_encoder g_enc;
static struct vn_cs_decoder g_dec;
static volatile uint8_t* g_window;          /* the host-visible window; the reply stream in its first chunk */
static uint64_t g_windowLen;
static uint8_t g_chunkUsed[kMaxChunks];
static uint32_t g_nextResource = kReplyResource + 1;
static uint64_t g_fence;
static size_t g_replyLen;
static uint32_t g_slowReplies;              /* replies that were not there when the fenced submission was answered */
static bool g_dead;                         /* the host stopped answering: every call fails at once from then on */

static void gpu_log(const char* line) { serial_puts(line); }

static bool flush(uint64_t fence) {                                    /* send what is batched */
    if (!g_enc.len) return true;
    bool ok = !g_dead && !g_enc.overflow && VirtioGpu_Submit3D(kCtxVenus, g_enc.buf, (uint32_t)g_enc.len, fence) == 0x1100;
    g_enc.len = 0; g_enc.overflow = false;
    return ok;
}
static bool room(size_t size) {                                         /* room for `size` more bytes, flushing if needed */
    if (g_dead || (g_enc.len + size > g_enc.cap && !flush(0))) return false;
    return size <= g_enc.cap;
}
static uint32_t peek32(size_t at) {
    return (uint32_t)g_window[at] | ((uint32_t)g_window[at + 1] << 8) | ((uint32_t)g_window[at + 2] << 16) | ((uint32_t)g_window[at + 3] << 24);
}
static void mark32(size_t at) { for (size_t i = 0; i < 4; i++) g_window[at + i] = 0xEE; }

/* A call with a reply: the reply stream rewound, then the command (encoded by the caller), then sent fenced and waited for. */
static bool begin_reply(size_t cmdSize, size_t replySize) {
    size_t seek = vn_sizeof_vkSeekReplyCommandStreamMESA(0);
    if (replySize < 4 || replySize > kReplySize || !room(seek + cmdSize)) return false;
    vn_encode_vkSeekReplyCommandStreamMESA(&g_enc, 0, 0);
    g_replyLen = replySize;
    mark32(0); mark32(replySize - 4);
    return true;
}
static bool wait_reply(void) {
    bool sent = flush(++g_fence);
    bool there = peek32(0) != kMarker && peek32(g_replyLen - 4) != kMarker;
    if (sent && !there) {                                               /* the fence did not hold the answer back: wait, ~2 s at most */
        g_slowReplies++;
        for (uint32_t spin = 0; spin < 200000000u && !there; spin++) {
            __asm__ volatile("pause");
            there = peek32(0) != kMarker && peek32(g_replyLen - 4) != kMarker;
        }
    }
    if (!(sent && there) && !g_dead) { g_dead = true; gpu_log("[GPU] Venus: the host stopped answering; the Venus device is lost\n"); }
    g_dec = (struct vn_cs_decoder){ g_window, 0, g_replyLen, !(sent && there) };
    return sent && there;
}

#define VN_RESULT(cmd, ...)                                                                                                         \
    (begin_reply(vn_sizeof_##cmd(__VA_ARGS__), vn_sizeof_##cmd##_reply(__VA_ARGS__))                                             \
         ? (vn_encode_##cmd(&g_enc, VK_COMMAND_GENERATE_REPLY_BIT_EXT, __VA_ARGS__),                                              \
            wait_reply() ? vn_decode_##cmd##_reply(&g_dec, __VA_ARGS__) : VK_ERROR_DEVICE_LOST)                                     \
         : VK_ERROR_DEVICE_LOST)
#define VN_VOID(cmd, ...)                                                                                                           \
    (begin_reply(vn_sizeof_##cmd(__VA_ARGS__), vn_sizeof_##cmd##_reply(__VA_ARGS__)) &&                                           \
     (vn_encode_##cmd(&g_enc, VK_COMMAND_GENERATE_REPLY_BIT_EXT, __VA_ARGS__), wait_reply()) &&                                   \
     (vn_decode_##cmd##_reply(&g_dec, __VA_ARGS__), !g_dec.fatal))
#define VN_ASYNC(cmd, ...) (room(vn_sizeof_##cmd(__VA_ARGS__)) && (vn_encode_##cmd(&g_enc, 0, __VA_ARGS__), true))

/* ---- the context and the host-visible window ---- */
static bool command(void* q, uint32_t len, uint32_t want) {
    uint32_t r[8];
    return VirtioGpu_Command(q, len, r, sizeof r) == want;
}

static uint64_t window_take(uint64_t size) {                            /* first fit; UINT64_MAX when there is no room */
    uint32_t chunks = (uint32_t)(g_windowLen / kChunk), need = (uint32_t)((size + kChunk - 1) / kChunk);
    if (chunks > kMaxChunks) chunks = kMaxChunks;
    for (uint32_t i = 1, run = 0; i < chunks; i++) {                    /* chunk 0 is the reply stream's */
        run = g_chunkUsed[i] ? 0 : run + 1;
        if (run == need) {
            for (uint32_t k = i + 1 - need; k <= i; k++) g_chunkUsed[k] = 1;
            return (uint64_t)(i + 1 - need) * kChunk;
        }
    }
    return UINT64_MAX;
}
static void window_give(uint64_t at, uint64_t size) {
    for (uint64_t k = at / kChunk; k < (at + size + kChunk - 1) / kChunk && k < kMaxChunks; k++) g_chunkUsed[k] = 0;
}

static bool setup(void) {
    uint32_t q[24];
    memset(q, 0, sizeof q);
    static const char name[] = "LazarusOS";
    q[0] = 0x200; q[4] = kCtxVenus; q[6] = sizeof name - 1; q[7] = kCapsetVenus;          /* CTX_CREATE, context_init: Venus */
    memcpy(q + 8, name, sizeof name - 1);
    if (!command(q, 96, 0x1100)) { gpu_log("[GPU] Venus: the host refused a Venus context\n"); return false; }
    memset(q, 0, sizeof q);
    q[0] = 0x10C; q[4] = kCtxVenus; q[6] = kReplyResource; q[7] = 2 /* HOST3D */; q[8] = 1 /* MAPPABLE */;   /* RESOURCE_CREATE_BLOB */
    q[12] = kReplySize;
    if (!command(q, 56, 0x1100)) { gpu_log("[GPU] Venus: no host blob for the reply stream\n"); return false; }
    memset(q, 0, sizeof q);
    q[0] = 0x208; q[4] = kCtxVenus; q[6] = kReplyResource;                                   /* RESOURCE_MAP_BLOB at window offset 0 */
    if (!command(q, 40, 0x1106)) { gpu_log("[GPU] Venus: the reply stream could not be mapped\n"); return false; }
    g_window = VirtioGpu_HostWindow(&g_windowLen);
    if (!g_window || g_windowLen < 2u * kChunk) { gpu_log("[GPU] Venus: no host-visible window to read replies in\n"); return false; }
    g_chunkUsed[0] = 1;
    g_enc.buf = (uint8_t*)(uintptr_t)PhysPages_Alloc(kStreamPages);
    g_enc.cap = g_enc.buf ? kStreamPages * PHYS_PAGE_SIZE : 0;
    if (!g_enc.buf) { gpu_log("[GPU] Venus: no memory for the command stream\n"); return false; }
    const VkCommandStreamDescriptionMESA stream = { .resourceId = kReplyResource, .offset = 0, .size = kReplySize };
    if (!VN_ASYNC(vkSetReplyCommandStreamMESA, &stream) || !flush(0)) { gpu_log("[GPU] Venus: the reply stream could not be set\n"); return false; }
    return true;
}

/* Memory the guest sees: exported as a mappable blob and mapped into the host-visible window. */
static bool map_slot(VnSlot* m) {
    if (m->map) return true;
    uint64_t at = window_take(m->size);
    if (at == UINT64_MAX || !flush(0)) return false;
    uint32_t q[16];
    memset(q, 0, sizeof q);
    q[0] = 0x10C; q[4] = kCtxVenus; q[6] = g_nextResource; q[7] = 2 /* HOST3D */; q[8] = 1 /* MAPPABLE */;   /* RESOURCE_CREATE_BLOB */
    q[10] = (uint32_t)m->id; q[11] = (uint32_t)(m->id >> 32); q[12] = (uint32_t)m->size; q[13] = (uint32_t)(m->size >> 32);
    if (!command(q, 56, 0x1100)) { window_give(at, m->size); return false; }
    memset(q, 0, sizeof q);
    q[0] = 0x208; q[4] = kCtxVenus; q[6] = g_nextResource; q[8] = (uint32_t)at; q[9] = (uint32_t)(at >> 32);   /* RESOURCE_MAP_BLOB */
    if (!command(q, 40, 0x1106)) {
        memset(q, 0, sizeof q); q[0] = 0x102; q[6] = g_nextResource; command(q, 32, 0x1100);   /* RESOURCE_UNREF */
        window_give(at, m->size);
        return false;
    }
    m->resource = g_nextResource++; m->at = at; m->map = g_window + at;
    return true;
}
static void unmap_slot(VnSlot* m) {
    if (!m->map) return;
    uint32_t q[8];
    memset(q, 0, sizeof q);
    q[0] = 0x209; q[4] = kCtxVenus; q[6] = m->resource; command(q, 32, 0x1100);               /* RESOURCE_UNMAP_BLOB */
    memset(q, 0, sizeof q);
    q[0] = 0x102; q[6] = m->resource; command(q, 32, 0x1100);                                 /* RESOURCE_UNREF */
    window_give(m->at, m->size);
    m->map = 0;
}

/* ---- the host's GPU ---- */
static VnSlot* g_instance;
static VnSlot* g_physical;
static VnSlot* g_device;                     /* the one host device everyone shares */
static VnSlot* g_queue;
static uint32_t g_queueFamily;
static VkPhysicalDeviceMemoryProperties g_memory;
static VkPhysicalDeviceFeatures g_enabled;   /* what the shared device was opened with */

VkPhysicalDevice Venus_PhysicalDevice(void) { return g_device && !g_dead ? (VkPhysicalDevice)(void*)g_physical : 0; }

static const char* device_type(VkPhysicalDeviceType t) {
    static const char* const k[] = { "other", "integrated", "discrete", "virtual", "CPU" };
    return (uint32_t)t <= 4u ? k[t] : "?";
}

/* A memory type with all of `want`, among `bits`; host-cached preferred where the guest maps, so its cached view stays the GPU's. */
static uint32_t memory_type(uint32_t bits, VkMemoryPropertyFlags want) {
    uint32_t found = UINT32_MAX;
    for (uint32_t i = 0; i < g_memory.memoryTypeCount; i++) {
        VkMemoryPropertyFlags f = g_memory.memoryTypes[i].propertyFlags;
        if (!(bits & (1u << i)) || (f & want) != want) continue;
        if ((want & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT) && (f & VK_MEMORY_PROPERTY_HOST_CACHED_BIT)) return i;
        if (found == UINT32_MAX) found = i;
    }
    return found;
}

static bool open_instance(void) {
    char line[200];
    /* no extensions named: the Venus ones are the protocol's, not the host driver's (naming them gives EXTENSION_NOT_PRESENT) */
    const VkApplicationInfo app = { .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO, .pApplicationName = "LazarusOS", .applicationVersion = 1,
                                    .pEngineName = "QuickDraw", .engineVersion = 1, .apiVersion = VK_API_VERSION_1_1 };
    const VkInstanceCreateInfo info = { .sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, .pApplicationInfo = &app };
    g_instance = new_slot(kPlain, 0);
    VkInstance inst = (VkInstance)(void*)g_instance;
    VkResult r = VN_RESULT(vkCreateInstance, &info, 0, &inst);
    snprintf(line, sizeof line, "[GPU] Venus: vkCreateInstance on the host: result %d\n", (int)r);
    gpu_log(line);
    if (r != VK_SUCCESS) return false;

    uint32_t count = 0;
    r = VN_RESULT(vkEnumeratePhysicalDevices, inst, &count, 0);
    snprintf(line, sizeof line, "[GPU] Venus: %u physical device(s) on the host\n", (unsigned)count);
    gpu_log(line);
    if (r != VK_SUCCESS || !count) return false;
    VkPhysicalDevice all[4];
    if (count > 4) count = 4;
    for (uint32_t i = 0; i < count; i++) all[i] = (VkPhysicalDevice)(void*)new_slot(kPlain, 0);
    r = VN_RESULT(vkEnumeratePhysicalDevices, inst, &count, all);
    if (r != VK_SUCCESS && r != VK_INCOMPLETE) return false;
    for (uint32_t i = 0; i < count; i++) {
        VkPhysicalDeviceProperties p;
        memset(&p, 0, sizeof p);
        if (!VN_VOID(vkGetPhysicalDeviceProperties, all[i], &p)) continue;
        p.deviceName[sizeof p.deviceName - 1] = 0;
        snprintf(line, sizeof line, "[GPU] Venus: device %u: '%s', %s, vendor 0x%04x device 0x%04x, Vulkan %u.%u.%u, driver 0x%08x\n",
                 (unsigned)i, p.deviceName, device_type(p.deviceType), (unsigned)p.vendorID, (unsigned)p.deviceID,
                 (unsigned)VK_API_VERSION_MAJOR(p.apiVersion), (unsigned)VK_API_VERSION_MINOR(p.apiVersion),
                 (unsigned)VK_API_VERSION_PATCH(p.apiVersion), (unsigned)p.driverVersion);
        gpu_log(line);
    }
    g_physical = slot(all[0]);
    return true;
}

static uint32_t g_nextRing = 1;                /* a queue's fences signal on its own ring, 1 and up */

static bool open_device(void) {
    char line[200];
    VkPhysicalDevice pd = (VkPhysicalDevice)(void*)g_physical;
    uint32_t families = 0;
    VkQueueFamilyProperties qf[8];
    if (!VN_VOID(vkGetPhysicalDeviceQueueFamilyProperties, pd, &families, 0)) return false;
    if (families > 8) families = 8;
    if (!VN_VOID(vkGetPhysicalDeviceQueueFamilyProperties, pd, &families, qf)) return false;
    g_queueFamily = UINT32_MAX;
    for (uint32_t i = 0; i < families && g_queueFamily == UINT32_MAX; i++)
        if (qf[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) g_queueFamily = i;
    if (g_queueFamily == UINT32_MAX) { gpu_log("[GPU] Venus: the host's GPU has no graphics queue\n"); return false; }
    if (!VN_VOID(vkGetPhysicalDeviceMemoryProperties, pd, &g_memory)) return false;
    VkPhysicalDeviceFeatures have;
    if (!VN_VOID(vkGetPhysicalDeviceFeatures, pd, &have)) return false;
    VkFormatProperties fp;
    if (!VN_VOID(vkGetPhysicalDeviceFormatProperties, pd, VK_FORMAT_B8G8R8A8_UNORM, &fp)) return false;
    snprintf(line, sizeof line, "[GPU] Venus: %u queue families (graphics: %u), %u memory types, B8G8R8A8 features linear 0x%x optimal 0x%x\n",
             (unsigned)families, (unsigned)g_queueFamily, (unsigned)g_memory.memoryTypeCount, (unsigned)fp.linearTilingFeatures,
             (unsigned)fp.optimalTilingFeatures);
    gpu_log(line);

    memset(&g_enabled, 0, sizeof g_enabled);
    g_enabled.logicOp = have.logicOp;                                   /* QuickDraw's XOR/OR/BIC transfer modes */
    const float priority = 1.0f;
    const VkDeviceQueueCreateInfo queue = { .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, .queueFamilyIndex = g_queueFamily,
                                            .queueCount = 1, .pQueuePriorities = &priority };
    const VkDeviceCreateInfo info = { .sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, .queueCreateInfoCount = 1, .pQueueCreateInfos = &queue,
                                      .pEnabledFeatures = &g_enabled };
    g_device = new_slot(kPlain, 0);
    VkDevice dev = (VkDevice)(void*)g_device;
    VkResult r = VN_RESULT(vkCreateDevice, pd, &info, 0, &dev);
    if (r != VK_SUCCESS) {
        snprintf(line, sizeof line, "[GPU] Venus: vkCreateDevice: result %d\n", (int)r); gpu_log(line);
        free_slot(g_device); g_device = 0;
        return false;
    }
    /* the host's renderer wants vkGetDeviceQueue2 naming the ring (1 and up) the queue's fences signal on */
    const VkDeviceQueueTimelineInfoMESA timeline = { .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_TIMELINE_INFO_MESA, .ringIdx = g_nextRing++ };
    const VkDeviceQueueInfo2 qi = { .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_INFO_2, .pNext = &timeline, .queueFamilyIndex = g_queueFamily };
    g_queue = new_slot(kPlain, 0);
    VkQueue q = (VkQueue)(void*)g_queue;
    return VN_ASYNC(vkGetDeviceQueue2, dev, &qi, &q) && flush(0);
}

/* ---- the Venus device's entry points (vk_venus.h) ---- */
#define OUT_HANDLE(T, var, kind, owner)                                                                                             \
    VnSlot* var##Slot = new_slot((kind), (owner));                                                                                \
    if (!var##Slot) return VK_ERROR_OUT_OF_HOST_MEMORY;                                                                            \
    T var = (T)(void*)var##Slot

void Venus_vkGetPhysicalDeviceProperties(VkPhysicalDevice physicalDevice, VkPhysicalDeviceProperties* pProperties) {
    if (!VN_VOID(vkGetPhysicalDeviceProperties, physicalDevice, pProperties)) memset(pProperties, 0, sizeof *pProperties);
}
void Venus_vkGetPhysicalDeviceFeatures(VkPhysicalDevice physicalDevice, VkPhysicalDeviceFeatures* pFeatures) {
    (void)physicalDevice;
    *pFeatures = g_enabled;                                             /* what the shared device has: no more can be asked for */
}
void Venus_vkGetPhysicalDeviceQueueFamilyProperties(VkPhysicalDevice physicalDevice, uint32_t* pCount, VkQueueFamilyProperties* pProps) {
    (void)physicalDevice;                                               /* one family: the shared device's graphics queue */
    if (!pProps) { *pCount = 1; return; }
    if (!*pCount) return;
    VkQueueFamilyProperties all[8];
    uint32_t n = 8;
    VkPhysicalDevice pd = (VkPhysicalDevice)(void*)g_physical;
    if (!VN_VOID(vkGetPhysicalDeviceQueueFamilyProperties, pd, &n, all) || g_queueFamily >= n) { *pCount = 0; return; }
    pProps[0] = all[g_queueFamily];
    pProps[0].queueCount = 1;
    *pCount = 1;
}
void Venus_vkGetPhysicalDeviceMemoryProperties(VkPhysicalDevice physicalDevice, VkPhysicalDeviceMemoryProperties* pMemoryProperties) {
    (void)physicalDevice;
    *pMemoryProperties = g_memory;
}
void Venus_vkGetPhysicalDeviceFormatProperties(VkPhysicalDevice physicalDevice, VkFormat format, VkFormatProperties* pFormatProperties) {
    if (!VN_VOID(vkGetPhysicalDeviceFormatProperties, physicalDevice, format, pFormatProperties)) memset(pFormatProperties, 0, sizeof *pFormatProperties);
}

/* The device extensions answered here, not by the host: putting an image over memory that already exists (see the top). */
static const char* const kExtensions[] = { VK_KHR_EXTERNAL_MEMORY_EXTENSION_NAME, VK_EXT_EXTERNAL_MEMORY_HOST_EXTENSION_NAME };
#define kExtensionCount (sizeof kExtensions / sizeof kExtensions[0])

VkResult Venus_vkEnumerateDeviceExtensionProperties(VkPhysicalDevice physicalDevice, const char* pLayerName, uint32_t* pPropertyCount,
                                                    VkExtensionProperties* pProperties) {
    (void)physicalDevice;
    if (pLayerName) return VK_ERROR_LAYER_NOT_PRESENT;
    if (!pProperties) { *pPropertyCount = kExtensionCount; return VK_SUCCESS; }
    uint32_t n = 0;
    for (; n < kExtensionCount && n < *pPropertyCount; n++) {
        memset(&pProperties[n], 0, sizeof pProperties[n]);
        strncpy(pProperties[n].extensionName, kExtensions[n], VK_MAX_EXTENSION_NAME_SIZE - 1);
        pProperties[n].specVersion = 1;
    }
    *pPropertyCount = n;
    return n < kExtensionCount ? VK_INCOMPLETE : VK_SUCCESS;
}

VkResult Venus_vkGetMemoryHostPointerPropertiesEXT(VkDevice device, VkExternalMemoryHandleTypeFlagBits handleType, const void* pHostPointer,
                                                    VkMemoryHostPointerPropertiesEXT* pMemoryHostPointerProperties) {
    (void)device; (void)handleType;
    for (uint32_t i = 0; i < kMaxSlots; i++)
        if (g_slots[i].id && g_slots[i].kind == kMemory && !g_slots[i].of && g_slots[i].map == pHostPointer) {
            pMemoryHostPointerProperties->memoryTypeBits = 1u << g_slots[i].type;
            return VK_SUCCESS;
        }
    return VK_ERROR_INVALID_EXTERNAL_HANDLE;
}

static uint32_t g_deviceUsers;

VkResult Venus_vkCreateDevice(VkPhysicalDevice physicalDevice, const VkDeviceCreateInfo* pCreateInfo, const VkAllocationCallbacks* pAllocator,
                              VkDevice* pDevice) {
    (void)physicalDevice; (void)pAllocator;
    for (uint32_t i = 0; i < pCreateInfo->enabledExtensionCount; i++) {
        bool known = false;
        for (uint32_t k = 0; k < kExtensionCount; k++) known = known || !strcmp(pCreateInfo->ppEnabledExtensionNames[i], kExtensions[k]);
        if (!known) return VK_ERROR_EXTENSION_NOT_PRESENT;
    }
    if (pCreateInfo->pEnabledFeatures && pCreateInfo->pEnabledFeatures->logicOp && !g_enabled.logicOp) return VK_ERROR_FEATURE_NOT_PRESENT;
    if (!g_device) return VK_ERROR_INITIALIZATION_FAILED;
    g_deviceUsers++;
    *pDevice = (VkDevice)(void*)g_device;                               /* the shared device (see the top) */
    return VK_SUCCESS;
}
void Venus_vkDestroyDevice(VkDevice device, const VkAllocationCallbacks* pAllocator) {
    (void)device; (void)pAllocator;
    if (g_deviceUsers) g_deviceUsers--;                                 /* the shared device stays open */
}
void Venus_vkGetDeviceQueue(VkDevice device, uint32_t queueFamilyIndex, uint32_t queueIndex, VkQueue* pQueue) {
    (void)device;
    *pQueue = !queueFamilyIndex && !queueIndex ? (VkQueue)(void*)g_queue : 0;
}
VkResult Venus_vkDeviceWaitIdle(VkDevice device) { return VN_RESULT(vkDeviceWaitIdle, device); }
VkResult Venus_vkQueueWaitIdle(VkQueue queue) { return VN_RESULT(vkQueueWaitIdle, queue); }

VkResult Venus_vkAllocateMemory(VkDevice device, const VkMemoryAllocateInfo* pAllocateInfo, const VkAllocationCallbacks* pAllocator,
                                VkDeviceMemory* pMemory) {
    for (const VkBaseInStructure* p = pAllocateInfo->pNext; p; p = p->pNext) {
        if (p->sType != VK_STRUCTURE_TYPE_IMPORT_MEMORY_HOST_POINTER_INFO_EXT) continue;
        const void* host = ((const VkImportMemoryHostPointerInfoEXT*)(const void*)p)->pHostPointer;
        for (uint32_t i = 0; i < kMaxSlots; i++) {
            const VnSlot* m = &g_slots[i];
            if (!m->id || m->kind != kMemory || m->of || !m->map || (uintptr_t)m->map != (uintptr_t)host || pAllocateInfo->allocationSize > m->size) continue;
            VnSlot* alias = new_slot(kMemory, 0);
            if (!alias) return VK_ERROR_OUT_OF_HOST_MEMORY;
            alias->id = m->id; alias->of = m; alias->map = m->map; alias->size = m->size; alias->type = m->type;
            *pMemory = (VkDeviceMemory)(void*)alias;
            return VK_SUCCESS;
        }
        return VK_ERROR_INVALID_EXTERNAL_HANDLE;                        /* memory this driver did not map */
    }
    if (pAllocateInfo->memoryTypeIndex >= g_memory.memoryTypeCount) return VK_ERROR_OUT_OF_DEVICE_MEMORY;
    VkMemoryAllocateInfo info = *pAllocateInfo;
    info.pNext = 0;
    if (g_memory.memoryTypes[info.memoryTypeIndex].propertyFlags & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT)
        info.allocationSize = (info.allocationSize + 4095u) & ~(VkDeviceSize)4095u;   /* mapped whole pages: the blob is page-sized */
    OUT_HANDLE(VkDeviceMemory, mem, kMemory, 0);
    VkResult r = VN_RESULT(vkAllocateMemory, device, &info, pAllocator, &mem);
    if (r != VK_SUCCESS) { free_slot(memSlot); return r; }
    memSlot->size = info.allocationSize; memSlot->type = info.memoryTypeIndex;
    *pMemory = mem;
    return VK_SUCCESS;
}
void Venus_vkFreeMemory(VkDevice device, VkDeviceMemory memory, const VkAllocationCallbacks* pAllocator) {
    VnSlot* m = slot(memory);
    if (!m) return;
    if (!m->of) { unmap_slot(m); VN_ASYNC(vkFreeMemory, device, memory, pAllocator); }   /* an import is only a second name */
    free_slot(m);
}
VkResult Venus_vkMapMemory(VkDevice device, VkDeviceMemory memory, VkDeviceSize offset, VkDeviceSize size, VkMemoryMapFlags flags, void** ppData) {
    (void)device; (void)size; (void)flags;
    VnSlot* m = slot(memory);
    if (!m) return VK_ERROR_MEMORY_MAP_FAILED;
    VnSlot* real = m->of ? slot(m->of) : m;
    if (!(g_memory.memoryTypes[real->type].propertyFlags & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT) || !map_slot(real)) return VK_ERROR_MEMORY_MAP_FAILED;
    *ppData = (void*)(uintptr_t)(real->map + offset);                  /* mapped until freed */
    return VK_SUCCESS;
}
void Venus_vkUnmapMemory(VkDevice device, VkDeviceMemory memory) { (void)device; (void)memory; }

VkResult Venus_vkCreateImage(VkDevice device, const VkImageCreateInfo* pCreateInfo, const VkAllocationCallbacks* pAllocator, VkImage* pImage) {
    OUT_HANDLE(VkImage, img, kPlain, 0);
    VkResult r = VN_RESULT(vkCreateImage, device, pCreateInfo, pAllocator, &img);
    if (r != VK_SUCCESS) { free_slot(imgSlot); return r; }
    *pImage = img;
    return VK_SUCCESS;
}
void Venus_vkDestroyImage(VkDevice device, VkImage image, const VkAllocationCallbacks* pAllocator) {
    if (image) { VN_ASYNC(vkDestroyImage, device, image, pAllocator); free_slot(image); }
}
void Venus_vkGetImageMemoryRequirements(VkDevice device, VkImage image, VkMemoryRequirements* pMemoryRequirements) {
    if (!VN_VOID(vkGetImageMemoryRequirements, device, image, pMemoryRequirements)) memset(pMemoryRequirements, 0, sizeof *pMemoryRequirements);
}
VkResult Venus_vkBindImageMemory(VkDevice device, VkImage image, VkDeviceMemory memory, VkDeviceSize memoryOffset) {
    return VN_RESULT(vkBindImageMemory, device, image, memory, memoryOffset);
}
void Venus_vkGetImageSubresourceLayout(VkDevice device, VkImage image, const VkImageSubresource* pSubresource, VkSubresourceLayout* pLayout) {
    if (!VN_VOID(vkGetImageSubresourceLayout, device, image, pSubresource, pLayout)) memset(pLayout, 0, sizeof *pLayout);
}

/* Objects made with a reply and destroyed without one, all alike. */
#define CREATE(Name, T, InfoT)                                                                                                      \
    VkResult Venus_vkCreate##Name(VkDevice device, const InfoT* pCreateInfo, const VkAllocationCallbacks* pAllocator, T* pOut) {    \
        OUT_HANDLE(T, obj, kPlain, 0);                                                                                              \
        VkResult r = VN_RESULT(vkCreate##Name, device, pCreateInfo, pAllocator, &obj);                                             \
        if (r != VK_SUCCESS) { free_slot(objSlot); return r; }                                                                     \
        *pOut = obj;                                                                                                                \
        return VK_SUCCESS;                                                                                                          \
    }                                                                                                                               \
    void Venus_vkDestroy##Name(VkDevice device, T obj, const VkAllocationCallbacks* pAllocator) {                                   \
        if (obj) { VN_ASYNC(vkDestroy##Name, device, obj, pAllocator); free_slot(obj); }                                           \
    }
CREATE(ImageView, VkImageView, VkImageViewCreateInfo)
CREATE(RenderPass, VkRenderPass, VkRenderPassCreateInfo)
CREATE(Framebuffer, VkFramebuffer, VkFramebufferCreateInfo)
CREATE(ShaderModule, VkShaderModule, VkShaderModuleCreateInfo)
CREATE(PipelineLayout, VkPipelineLayout, VkPipelineLayoutCreateInfo)
CREATE(Sampler, VkSampler, VkSamplerCreateInfo)
CREATE(DescriptorSetLayout, VkDescriptorSetLayout, VkDescriptorSetLayoutCreateInfo)
CREATE(Fence, VkFence, VkFenceCreateInfo)

VkResult Venus_vkCreateCommandPool(VkDevice device, const VkCommandPoolCreateInfo* pCreateInfo, const VkAllocationCallbacks* pAllocator,
                                   VkCommandPool* pCommandPool) {
    VkCommandPoolCreateInfo info = *pCreateInfo;
    info.queueFamilyIndex = g_queueFamily;                              /* the one family shown (0) is the host's graphics family */
    OUT_HANDLE(VkCommandPool, pool, kPlain, 0);
    VkResult r = VN_RESULT(vkCreateCommandPool, device, &info, pAllocator, &pool);
    if (r != VK_SUCCESS) { free_slot(poolSlot); return r; }
    *pCommandPool = pool;
    return VK_SUCCESS;
}
void Venus_vkDestroyCommandPool(VkDevice device, VkCommandPool commandPool, const VkAllocationCallbacks* pAllocator) {
    if (!commandPool) return;
    VN_ASYNC(vkDestroyCommandPool, device, commandPool, pAllocator);
    free_owned(commandPool, kCommandBuffer);
    free_slot(commandPool);
}
VkResult Venus_vkCreateDescriptorPool(VkDevice device, const VkDescriptorPoolCreateInfo* pCreateInfo, const VkAllocationCallbacks* pAllocator,
                                      VkDescriptorPool* pDescriptorPool) {
    OUT_HANDLE(VkDescriptorPool, pool, kPlain, 0);
    VkResult r = VN_RESULT(vkCreateDescriptorPool, device, pCreateInfo, pAllocator, &pool);
    if (r != VK_SUCCESS) { free_slot(poolSlot); return r; }
    *pDescriptorPool = pool;
    return VK_SUCCESS;
}
void Venus_vkDestroyDescriptorPool(VkDevice device, VkDescriptorPool descriptorPool, const VkAllocationCallbacks* pAllocator) {
    if (!descriptorPool) return;
    VN_ASYNC(vkDestroyDescriptorPool, device, descriptorPool, pAllocator);
    free_owned(descriptorPool, kDescriptorSet);
    free_slot(descriptorPool);
}
VkResult Venus_vkResetDescriptorPool(VkDevice device, VkDescriptorPool descriptorPool, VkDescriptorPoolResetFlags flags) {
    free_owned(descriptorPool, kDescriptorSet);
    return VN_ASYNC(vkResetDescriptorPool, device, descriptorPool, flags) ? VK_SUCCESS : VK_ERROR_DEVICE_LOST;
}

VkResult Venus_vkAllocateCommandBuffers(VkDevice device, const VkCommandBufferAllocateInfo* pAllocateInfo, VkCommandBuffer* pCommandBuffers) {
    uint32_t n = pAllocateInfo->commandBufferCount;
    for (uint32_t i = 0; i < n; i++) {
        VnSlot* s = new_slot(kCommandBuffer, slot(pAllocateInfo->commandPool));
        if (!s) { for (uint32_t k = 0; k < i; k++) free_slot(pCommandBuffers[k]); return VK_ERROR_OUT_OF_HOST_MEMORY; }
        pCommandBuffers[i] = (VkCommandBuffer)(void*)s;
    }
    VkResult r = VN_RESULT(vkAllocateCommandBuffers, device, pAllocateInfo, pCommandBuffers);
    if (r != VK_SUCCESS) for (uint32_t i = 0; i < n; i++) { free_slot(pCommandBuffers[i]); pCommandBuffers[i] = 0; }
    return r;
}
void Venus_vkFreeCommandBuffers(VkDevice device, VkCommandPool commandPool, uint32_t commandBufferCount, const VkCommandBuffer* pCommandBuffers) {
    VN_ASYNC(vkFreeCommandBuffers, device, commandPool, commandBufferCount, pCommandBuffers);
    for (uint32_t i = 0; i < commandBufferCount; i++) free_slot(pCommandBuffers[i]);
}
VkResult Venus_vkAllocateDescriptorSets(VkDevice device, const VkDescriptorSetAllocateInfo* pAllocateInfo, VkDescriptorSet* pDescriptorSets) {
    uint32_t n = pAllocateInfo->descriptorSetCount;
    for (uint32_t i = 0; i < n; i++) {
        VnSlot* s = new_slot(kDescriptorSet, slot(pAllocateInfo->descriptorPool));
        if (!s) { for (uint32_t k = 0; k < i; k++) free_slot(pDescriptorSets[k]); return VK_ERROR_OUT_OF_HOST_MEMORY; }
        pDescriptorSets[i] = (VkDescriptorSet)(void*)s;
    }
    VkResult r = VN_RESULT(vkAllocateDescriptorSets, device, pAllocateInfo, pDescriptorSets);
    if (r != VK_SUCCESS) for (uint32_t i = 0; i < n; i++) { free_slot(pDescriptorSets[i]); pDescriptorSets[i] = 0; }
    return r;
}
VkResult Venus_vkFreeDescriptorSets(VkDevice device, VkDescriptorPool descriptorPool, uint32_t descriptorSetCount, const VkDescriptorSet* pDescriptorSets) {
    bool ok = VN_ASYNC(vkFreeDescriptorSets, device, descriptorPool, descriptorSetCount, pDescriptorSets);
    for (uint32_t i = 0; i < descriptorSetCount; i++) free_slot(pDescriptorSets[i]);
    return ok ? VK_SUCCESS : VK_ERROR_DEVICE_LOST;
}
void Venus_vkUpdateDescriptorSets(VkDevice device, uint32_t descriptorWriteCount, const VkWriteDescriptorSet* pDescriptorWrites,
                                  uint32_t descriptorCopyCount, const VkCopyDescriptorSet* pDescriptorCopies) {
    VN_ASYNC(vkUpdateDescriptorSets, device, descriptorWriteCount, pDescriptorWrites, descriptorCopyCount, pDescriptorCopies);
}

VkResult Venus_vkCreateGraphicsPipelines(VkDevice device, VkPipelineCache pipelineCache, uint32_t createInfoCount,
                                         const VkGraphicsPipelineCreateInfo* pCreateInfos, const VkAllocationCallbacks* pAllocator, VkPipeline* pPipelines) {
    for (uint32_t i = 0; i < createInfoCount; i++) {
        VnSlot* s = new_slot(kPlain, 0);
        if (!s) { for (uint32_t k = 0; k < i; k++) free_slot(pPipelines[k]); return VK_ERROR_OUT_OF_HOST_MEMORY; }
        pPipelines[i] = (VkPipeline)(void*)s;
    }
    VkResult r = VN_RESULT(vkCreateGraphicsPipelines, device, pipelineCache, createInfoCount, pCreateInfos, pAllocator, pPipelines);
    if (r != VK_SUCCESS) for (uint32_t i = 0; i < createInfoCount; i++) { free_slot(pPipelines[i]); pPipelines[i] = 0; }
    return r;
}
void Venus_vkDestroyPipeline(VkDevice device, VkPipeline pipeline, const VkAllocationCallbacks* pAllocator) {
    if (pipeline) { VN_ASYNC(vkDestroyPipeline, device, pipeline, pAllocator); free_slot(pipeline); }
}

VkResult Venus_vkResetFences(VkDevice device, uint32_t fenceCount, const VkFence* pFences) {
    return VN_ASYNC(vkResetFences, device, fenceCount, pFences) ? VK_SUCCESS : VK_ERROR_DEVICE_LOST;
}
VkResult Venus_vkGetFenceStatus(VkDevice device, VkFence fence) { return VN_RESULT(vkGetFenceStatus, device, fence); }
VkResult Venus_vkWaitForFences(VkDevice device, uint32_t fenceCount, const VkFence* pFences, VkBool32 waitAll, uint64_t timeout) {
    return VN_RESULT(vkWaitForFences, device, fenceCount, pFences, waitAll, timeout);     /* waited for on the host */
}
VkResult Venus_vkQueueSubmit(VkQueue queue, uint32_t submitCount, const VkSubmitInfo* pSubmits, VkFence fence) {
    return VN_ASYNC(vkQueueSubmit, queue, submitCount, pSubmits, fence) ? VK_SUCCESS : VK_ERROR_DEVICE_LOST;
}

/* Recording: sent as it is recorded, batched; the host records into its own command buffer as the stream arrives. */
VkResult Venus_vkBeginCommandBuffer(VkCommandBuffer commandBuffer, const VkCommandBufferBeginInfo* pBeginInfo) {
    return VN_ASYNC(vkBeginCommandBuffer, commandBuffer, pBeginInfo) ? VK_SUCCESS : VK_ERROR_DEVICE_LOST;
}
VkResult Venus_vkEndCommandBuffer(VkCommandBuffer commandBuffer) {
    return VN_ASYNC(vkEndCommandBuffer, commandBuffer) ? VK_SUCCESS : VK_ERROR_DEVICE_LOST;
}
VkResult Venus_vkResetCommandBuffer(VkCommandBuffer commandBuffer, VkCommandBufferResetFlags flags) {
    return VN_ASYNC(vkResetCommandBuffer, commandBuffer, flags) ? VK_SUCCESS : VK_ERROR_DEVICE_LOST;
}
void Venus_vkCmdClearColorImage(VkCommandBuffer commandBuffer, VkImage image, VkImageLayout imageLayout, const VkClearColorValue* pColor,
                                uint32_t rangeCount, const VkImageSubresourceRange* pRanges) {
    VN_ASYNC(vkCmdClearColorImage, commandBuffer, image, imageLayout, pColor, rangeCount, pRanges);
}
void Venus_vkCmdCopyImage(VkCommandBuffer commandBuffer, VkImage srcImage, VkImageLayout srcImageLayout, VkImage dstImage,
                          VkImageLayout dstImageLayout, uint32_t regionCount, const VkImageCopy* pRegions) {
    VN_ASYNC(vkCmdCopyImage, commandBuffer, srcImage, srcImageLayout, dstImage, dstImageLayout, regionCount, pRegions);
}
void Venus_vkCmdBlitImage(VkCommandBuffer commandBuffer, VkImage srcImage, VkImageLayout srcImageLayout, VkImage dstImage,
                          VkImageLayout dstImageLayout, uint32_t regionCount, const VkImageBlit* pRegions, VkFilter filter) {
    VN_ASYNC(vkCmdBlitImage, commandBuffer, srcImage, srcImageLayout, dstImage, dstImageLayout, regionCount, pRegions, filter);
}
void Venus_vkCmdPipelineBarrier(VkCommandBuffer commandBuffer, VkPipelineStageFlags srcStageMask, VkPipelineStageFlags dstStageMask,
                                VkDependencyFlags dependencyFlags, uint32_t memoryBarrierCount, const VkMemoryBarrier* pMemoryBarriers,
                                uint32_t bufferMemoryBarrierCount, const VkBufferMemoryBarrier* pBufferMemoryBarriers,
                                uint32_t imageMemoryBarrierCount, const VkImageMemoryBarrier* pImageMemoryBarriers) {
    VN_ASYNC(vkCmdPipelineBarrier, commandBuffer, srcStageMask, dstStageMask, dependencyFlags, memoryBarrierCount, pMemoryBarriers,
             bufferMemoryBarrierCount, pBufferMemoryBarriers, imageMemoryBarrierCount, pImageMemoryBarriers);
}
void Venus_vkCmdBeginRenderPass(VkCommandBuffer commandBuffer, const VkRenderPassBeginInfo* pRenderPassBegin, VkSubpassContents contents) {
    VN_ASYNC(vkCmdBeginRenderPass, commandBuffer, pRenderPassBegin, contents);
}
void Venus_vkCmdEndRenderPass(VkCommandBuffer commandBuffer) { VN_ASYNC(vkCmdEndRenderPass, commandBuffer); }
void Venus_vkCmdClearAttachments(VkCommandBuffer commandBuffer, uint32_t attachmentCount, const VkClearAttachment* pAttachments,
                                 uint32_t rectCount, const VkClearRect* pRects) {
    VN_ASYNC(vkCmdClearAttachments, commandBuffer, attachmentCount, pAttachments, rectCount, pRects);
}
void Venus_vkCmdBindDescriptorSets(VkCommandBuffer commandBuffer, VkPipelineBindPoint pipelineBindPoint, VkPipelineLayout layout, uint32_t firstSet,
                                   uint32_t descriptorSetCount, const VkDescriptorSet* pDescriptorSets, uint32_t dynamicOffsetCount,
                                   const uint32_t* pDynamicOffsets) {
    VN_ASYNC(vkCmdBindDescriptorSets, commandBuffer, pipelineBindPoint, layout, firstSet, descriptorSetCount, pDescriptorSets,
             dynamicOffsetCount, pDynamicOffsets);
}
void Venus_vkCmdBindPipeline(VkCommandBuffer commandBuffer, VkPipelineBindPoint pipelineBindPoint, VkPipeline pipeline) {
    VN_ASYNC(vkCmdBindPipeline, commandBuffer, pipelineBindPoint, pipeline);
}
void Venus_vkCmdPushConstants(VkCommandBuffer commandBuffer, VkPipelineLayout layout, VkShaderStageFlags stageFlags, uint32_t offset, uint32_t size,
                              const void* pValues) {
    VN_ASYNC(vkCmdPushConstants, commandBuffer, layout, stageFlags, offset, size, pValues);
}
void Venus_vkCmdSetViewport(VkCommandBuffer commandBuffer, uint32_t firstViewport, uint32_t viewportCount, const VkViewport* pViewports) {
    VN_ASYNC(vkCmdSetViewport, commandBuffer, firstViewport, viewportCount, pViewports);
}
void Venus_vkCmdSetScissor(VkCommandBuffer commandBuffer, uint32_t firstScissor, uint32_t scissorCount, const VkRect2D* pScissors) {
    VN_ASYNC(vkCmdSetScissor, commandBuffer, firstScissor, scissorCount, pScissors);
}
void Venus_vkCmdDraw(VkCommandBuffer commandBuffer, uint32_t vertexCount, uint32_t instanceCount, uint32_t firstVertex, uint32_t firstInstance) {
    VN_ASYNC(vkCmdDraw, commandBuffer, vertexCount, instanceCount, firstVertex, firstInstance);
}

/* ---- the desktop surface in host memory ---- */
/* Memory for the desktop surface: room for a linear B8G8R8A8 image of at most maxWidth x height whose rows fit QuickDraw's 14-bit
 * rowBytes, mapped, host-cached. The pitch the host's GPU gives such rows comes back (the surface's width is pitch / 4). QuickDraw
 * then puts its screen image over this memory (VK_EXT_external_memory_host, answered above): the screen is the GPU's. */
void* Venus_SurfaceMemory(uint32_t maxWidth, uint32_t height, uint32_t* pitch) {
    if (!g_device || g_dead) return 0;
    VkDevice dev = (VkDevice)(void*)g_device;
    VkImageCreateInfo ci = { .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = VK_IMAGE_TYPE_2D, .format = VK_FORMAT_B8G8R8A8_UNORM,
                             .extent = { maxWidth, height, 1 }, .mipLevels = 1, .arrayLayers = 1, .samples = VK_SAMPLE_COUNT_1_BIT,
                             .tiling = VK_IMAGE_TILING_LINEAR, .usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT |
                                      VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                             .sharingMode = VK_SHARING_MODE_EXCLUSIVE, .initialLayout = VK_IMAGE_LAYOUT_PREINITIALIZED };
    VkImage probe = 0;
    VkSubresourceLayout lay;
    memset(&lay, 0, sizeof lay);
    for (;;) {                                                          /* narrower until a row fits in 14 bits */
        if (Venus_vkCreateImage(dev, &ci, 0, &probe) != VK_SUCCESS) return 0;
        const VkImageSubresource sub = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0 };
        Venus_vkGetImageSubresourceLayout(dev, probe, &sub, &lay);
        if (lay.rowPitch && lay.rowPitch <= 0x3FFFu && !lay.offset) break;
        Venus_vkDestroyImage(dev, probe, 0); probe = 0;
        if (ci.extent.width <= 64u || !lay.rowPitch) return 0;
        ci.extent.width -= 16u;
    }
    VkMemoryRequirements req;
    Venus_vkGetImageMemoryRequirements(dev, probe, &req);
    Venus_vkDestroyImage(dev, probe, 0);
    uint32_t type = memory_type(req.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    if (type == UINT32_MAX) return 0;
    const VkMemoryAllocateInfo ai = { .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = req.size, .memoryTypeIndex = type };
    VkDeviceMemory mem = 0;
    void* p = 0;
    if (Venus_vkAllocateMemory(dev, &ai, 0, &mem) != VK_SUCCESS) return 0;
    if (Venus_vkMapMemory(dev, mem, 0, VK_WHOLE_SIZE, 0, &p) != VK_SUCCESS) { Venus_vkFreeMemory(dev, mem, 0); return 0; }
    *pitch = (uint32_t)lay.rowPitch;
    char line[160];
    snprintf(line, sizeof line, "[GPU] Venus: desktop surface in host memory, %ux%u (pitch %u), %llu KiB of the window\n",
             (unsigned)(lay.rowPitch / 4u), (unsigned)height, (unsigned)lay.rowPitch, (unsigned long long)(req.size >> 10));
    gpu_log(line);
    return p;
}

/* ---- the self-test (stage 3) ---- */
#define kSize 64u                                    /* the target image, kSize x kSize B8G8R8A8 */
#define kRed   0xFFFF0000u                           /* the pixels as they lie in memory: B, G, R, A */
#define kBlue  0xFF0000FFu
#define kGreen 0xFF00FF00u

#include "gen/qd_composite_spv.h"

typedef struct { int32_t rect[4]; int32_t target[2]; int32_t offset[2]; float opacity; uint32_t flags; } Layer;   /* composite.glsl */

static bool image(VkDevice dev, VkImage* img, VkDeviceMemory* mem, uint32_t size, VkImageUsageFlags usage) {
    const VkImageCreateInfo info = { .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = VK_IMAGE_TYPE_2D,
                                     .format = VK_FORMAT_B8G8R8A8_UNORM, .extent = { size, size, 1 }, .mipLevels = 1, .arrayLayers = 1,
                                     .samples = VK_SAMPLE_COUNT_1_BIT, .tiling = VK_IMAGE_TILING_OPTIMAL, .usage = usage,
                                     .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED };
    if (Venus_vkCreateImage(dev, &info, 0, img) != VK_SUCCESS) return false;
    VkMemoryRequirements req;
    Venus_vkGetImageMemoryRequirements(dev, *img, &req);
    uint32_t type = memory_type(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (type == UINT32_MAX) type = memory_type(req.memoryTypeBits, 0);
    const VkMemoryAllocateInfo alloc = { .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = req.size, .memoryTypeIndex = type };
    return Venus_vkAllocateMemory(dev, &alloc, 0, mem) == VK_SUCCESS && Venus_vkBindImageMemory(dev, *img, *mem, 0) == VK_SUCCESS;
}

static void barrier(VkCommandBuffer cb, VkImage img, VkImageLayout from, VkImageLayout to, VkAccessFlags srcAccess, VkAccessFlags dstAccess,
                    VkPipelineStageFlags srcStage, VkPipelineStageFlags dstStage) {
    const VkImageMemoryBarrier b = { .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, .srcAccessMask = srcAccess, .dstAccessMask = dstAccess,
                                     .oldLayout = from, .newLayout = to, .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                                     .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .image = img,
                                     .subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 } };
    Venus_vkCmdPipelineBarrier(cb, srcStage, dstStage, 0, 0, 0, 0, 0, 1, &b);
}

static const char* g_step = "start";                 /* the step that failed, for the log */
#define STEP(name, ok) do { g_step = (name); if (!(ok)) goto out; } while (0)

static void self_test(void) {
    char line[200];
    bool passed = false;
    uint32_t got[3] = { 0, 0, 0 };
    VkDevice dev = (VkDevice)(void*)g_device;
    VkImage target = 0, layer = 0;
    VkDeviceMemory targetMem = 0, layerMem = 0, bufferMem = 0;
    VkBuffer buffer = 0;
    VkImageView targetView = 0, layerView = 0;
    VkRenderPass pass = 0;
    VkFramebuffer fb = 0;
    VkShaderModule vert = 0, frag = 0;
    VkSampler sampler = 0;
    VkDescriptorSetLayout setLayout = 0;
    VkPipelineLayout pipeLayout = 0;
    VkPipeline pipe = 0;
    VkDescriptorPool pool = 0;
    VkDescriptorSet set = 0;
    VkCommandPool cmdPool = 0;
    VkCommandBuffer cb = 0;
    VkFence fence = 0;
    volatile uint8_t* pixels = 0;

    STEP("target image", image(dev, &target, &targetMem, kSize, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
                                                              VK_IMAGE_USAGE_TRANSFER_DST_BIT));
    STEP("layer image", image(dev, &layer, &layerMem, 8, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT));
    {   /* the readback buffer, in host-visible memory the guest maps */
        const VkBufferCreateInfo info = { .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = kSize * kSize * 4,
                                          .usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT, .sharingMode = VK_SHARING_MODE_EXCLUSIVE };
        VnSlot* bs = new_slot(kPlain, 0);
        STEP("buffer slot", bs != 0);
        buffer = (VkBuffer)(void*)bs;
        STEP("vkCreateBuffer", VN_RESULT(vkCreateBuffer, dev, &info, 0, &buffer) == VK_SUCCESS);
        VkMemoryRequirements req;
        STEP("vkGetBufferMemoryRequirements", VN_VOID(vkGetBufferMemoryRequirements, dev, buffer, &req));
        uint32_t type = memory_type(req.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        STEP("host-visible memory type", type != UINT32_MAX);
        const VkMemoryAllocateInfo alloc = { .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = req.size, .memoryTypeIndex = type };
        STEP("vkAllocateMemory (host-visible)", Venus_vkAllocateMemory(dev, &alloc, 0, &bufferMem) == VK_SUCCESS);
        STEP("vkBindBufferMemory", VN_RESULT(vkBindBufferMemory, dev, buffer, bufferMem, 0) == VK_SUCCESS);
        void* p = 0;
        STEP("vkMapMemory", Venus_vkMapMemory(dev, bufferMem, 0, VK_WHOLE_SIZE, 0, &p) == VK_SUCCESS);
        pixels = p;
        for (uint32_t i = 0; i < kSize * kSize * 4; i++) pixels[i] = 0x5A;    /* so a copy that never happened is seen */
    }
    {
        const VkImageViewCreateInfo info = { .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = target, .viewType = VK_IMAGE_VIEW_TYPE_2D,
                                             .format = VK_FORMAT_B8G8R8A8_UNORM, .subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 } };
        STEP("vkCreateImageView", Venus_vkCreateImageView(dev, &info, 0, &targetView) == VK_SUCCESS);
        VkImageViewCreateInfo li = info;
        li.image = layer;
        STEP("vkCreateImageView (layer)", Venus_vkCreateImageView(dev, &li, 0, &layerView) == VK_SUCCESS);
    }
    {
        const VkAttachmentDescription att = { .format = VK_FORMAT_B8G8R8A8_UNORM, .samples = VK_SAMPLE_COUNT_1_BIT,
                                              .loadOp = VK_ATTACHMENT_LOAD_OP_LOAD, .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
                                              .stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE, .stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
                                              .initialLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                                              .finalLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL };
        const VkAttachmentReference ref = { 0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL };
        const VkSubpassDescription sub = { .pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS, .colorAttachmentCount = 1, .pColorAttachments = &ref };
        const VkRenderPassCreateInfo info = { .sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO, .attachmentCount = 1, .pAttachments = &att,
                                              .subpassCount = 1, .pSubpasses = &sub };
        STEP("vkCreateRenderPass", Venus_vkCreateRenderPass(dev, &info, 0, &pass) == VK_SUCCESS);
        const VkFramebufferCreateInfo fi = { .sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO, .renderPass = pass, .attachmentCount = 1,
                                             .pAttachments = &targetView, .width = kSize, .height = kSize, .layers = 1 };
        STEP("vkCreateFramebuffer", Venus_vkCreateFramebuffer(dev, &fi, 0, &fb) == VK_SUCCESS);
    }
    {   /* QuickDraw's composite pipeline: a sampled layer blended over the target */
        const VkShaderModuleCreateInfo vi = { .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = kQDCompositeVert_size, .pCode = kQDCompositeVert };
        const VkShaderModuleCreateInfo fi = { .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = kQDCompositeFrag_size, .pCode = kQDCompositeFrag };
        STEP("vkCreateShaderModule", Venus_vkCreateShaderModule(dev, &vi, 0, &vert) == VK_SUCCESS &&
                                     Venus_vkCreateShaderModule(dev, &fi, 0, &frag) == VK_SUCCESS);
        const VkSamplerCreateInfo si = { .sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO, .magFilter = VK_FILTER_NEAREST, .minFilter = VK_FILTER_NEAREST,
                                         .addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, .addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
                                         .addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, .maxLod = 0.0f };
        STEP("vkCreateSampler", Venus_vkCreateSampler(dev, &si, 0, &sampler) == VK_SUCCESS);
        const VkDescriptorSetLayoutBinding binding = { 0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, 0 };
        const VkDescriptorSetLayoutCreateInfo dl = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .bindingCount = 1, .pBindings = &binding };
        STEP("vkCreateDescriptorSetLayout", Venus_vkCreateDescriptorSetLayout(dev, &dl, 0, &setLayout) == VK_SUCCESS);
        const VkPushConstantRange range = { VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(Layer) };
        const VkPipelineLayoutCreateInfo pl = { .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 1, .pSetLayouts = &setLayout,
                                                .pushConstantRangeCount = 1, .pPushConstantRanges = &range };
        STEP("vkCreatePipelineLayout", Venus_vkCreatePipelineLayout(dev, &pl, 0, &pipeLayout) == VK_SUCCESS);

        const VkPipelineShaderStageCreateInfo stages[2] = {
            { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_VERTEX_BIT, .module = vert, .pName = "main" },
            { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_FRAGMENT_BIT, .module = frag, .pName = "main" } };
        const VkPipelineVertexInputStateCreateInfo vin = { .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO };
        const VkPipelineInputAssemblyStateCreateInfo ia = { .sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
                                                            .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST };
        const VkViewport vp = { 0.0f, 0.0f, (float)kSize, (float)kSize, 0.0f, 1.0f };
        const VkRect2D sc = { { 0, 0 }, { kSize, kSize } };
        const VkPipelineViewportStateCreateInfo vs = { .sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO, .viewportCount = 1,
                                                       .pViewports = &vp, .scissorCount = 1, .pScissors = &sc };
        const VkPipelineRasterizationStateCreateInfo rs = { .sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
                                                            .polygonMode = VK_POLYGON_MODE_FILL, .cullMode = VK_CULL_MODE_NONE,
                                                            .frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE, .lineWidth = 1.0f };
        const VkPipelineMultisampleStateCreateInfo ms = { .sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
                                                          .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT };
        const VkPipelineColorBlendAttachmentState blend = { .blendEnable = VK_TRUE, .srcColorBlendFactor = VK_BLEND_FACTOR_ONE,
                                                            .dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA, .colorBlendOp = VK_BLEND_OP_ADD,
                                                            .srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE,
                                                            .dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA, .alphaBlendOp = VK_BLEND_OP_ADD,
                                                            .colorWriteMask = 0xF };
        const VkPipelineColorBlendStateCreateInfo cbs = { .sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO, .attachmentCount = 1,
                                                          .pAttachments = &blend };
        const VkGraphicsPipelineCreateInfo gi = { .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, .stageCount = 2, .pStages = stages,
                                                  .pVertexInputState = &vin, .pInputAssemblyState = &ia, .pViewportState = &vs,
                                                  .pRasterizationState = &rs, .pMultisampleState = &ms, .pColorBlendState = &cbs,
                                                  .layout = pipeLayout, .renderPass = pass, .subpass = 0 };
        STEP("vkCreateGraphicsPipelines", Venus_vkCreateGraphicsPipelines(dev, 0, 1, &gi, 0, &pipe) == VK_SUCCESS);

        const VkDescriptorPoolSize ps = { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1 };
        const VkDescriptorPoolCreateInfo dp = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
                                                .flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT, .maxSets = 1, .poolSizeCount = 1, .pPoolSizes = &ps };
        STEP("vkCreateDescriptorPool", Venus_vkCreateDescriptorPool(dev, &dp, 0, &pool) == VK_SUCCESS);
        const VkDescriptorSetAllocateInfo da = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, .descriptorPool = pool,
                                                 .descriptorSetCount = 1, .pSetLayouts = &setLayout };
        STEP("vkAllocateDescriptorSets", Venus_vkAllocateDescriptorSets(dev, &da, &set) == VK_SUCCESS);
        const VkDescriptorImageInfo ii = { sampler, layerView, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
        const VkWriteDescriptorSet w = { .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = set, .dstBinding = 0, .descriptorCount = 1,
                                         .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .pImageInfo = &ii };
        Venus_vkUpdateDescriptorSets(dev, 1, &w, 0, 0);
    }
    {
        const VkCommandPoolCreateInfo cp = { .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
                                             .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT, .queueFamilyIndex = g_queueFamily };
        STEP("vkCreateCommandPool", Venus_vkCreateCommandPool(dev, &cp, 0, &cmdPool) == VK_SUCCESS);
        const VkCommandBufferAllocateInfo ca = { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, .commandPool = cmdPool,
                                                 .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY, .commandBufferCount = 1 };
        STEP("vkAllocateCommandBuffers", Venus_vkAllocateCommandBuffers(dev, &ca, &cb) == VK_SUCCESS);
        const VkFenceCreateInfo fi = { .sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO };
        STEP("vkCreateFence", Venus_vkCreateFence(dev, &fi, 0, &fence) == VK_SUCCESS);
    }
    {   /* record: clear red, a blue ClearAttachments square, the green layer composited, copied out */
        const VkCommandBufferBeginInfo bi = { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT };
        STEP("vkBeginCommandBuffer", Venus_vkBeginCommandBuffer(cb, &bi) == VK_SUCCESS);
        const VkImageSubresourceRange all = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
        const VkClearColorValue red = { .float32 = { 1.0f, 0.0f, 0.0f, 1.0f } }, green = { .float32 = { 0.0f, 1.0f, 0.0f, 1.0f } };
        barrier(cb, target, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0, VK_ACCESS_TRANSFER_WRITE_BIT,
                VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
        barrier(cb, layer, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0, VK_ACCESS_TRANSFER_WRITE_BIT,
                VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
        Venus_vkCmdClearColorImage(cb, target, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &red, 1, &all);
        Venus_vkCmdClearColorImage(cb, layer, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &green, 1, &all);
        barrier(cb, target, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_ACCESS_TRANSFER_WRITE_BIT,
                VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT);
        barrier(cb, layer, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_ACCESS_TRANSFER_WRITE_BIT,
                VK_ACCESS_SHADER_READ_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
        const VkRenderPassBeginInfo rb = { .sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, .renderPass = pass, .framebuffer = fb,
                                           .renderArea = { { 0, 0 }, { kSize, kSize } } };
        Venus_vkCmdBeginRenderPass(cb, &rb, VK_SUBPASS_CONTENTS_INLINE);
        const VkClearAttachment ca = { VK_IMAGE_ASPECT_COLOR_BIT, 0, { .color = { .float32 = { 0.0f, 0.0f, 1.0f, 1.0f } } } };
        const VkClearRect cr = { { { 16, 16 }, { 16, 16 } }, 0, 1 };
        Venus_vkCmdClearAttachments(cb, 1, &ca, 1, &cr);
        Venus_vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
        Venus_vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeLayout, 0, 1, &set, 0, 0);
        const VkViewport vp = { 0.0f, 0.0f, (float)kSize, (float)kSize, 0.0f, 1.0f };
        const VkRect2D sc = { { 0, 0 }, { kSize, kSize } };
        Venus_vkCmdSetViewport(cb, 0, 1, &vp);
        Venus_vkCmdSetScissor(cb, 0, 1, &sc);
        const Layer l = { { 40, 40, 48, 48 }, { (int32_t)kSize, (int32_t)kSize }, { 40, 40 }, 1.0f, 0 };
        Venus_vkCmdPushConstants(cb, pipeLayout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof l, &l);
        Venus_vkCmdDraw(cb, 6, 1, 0, 0);
        Venus_vkCmdEndRenderPass(cb);
        barrier(cb, target, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                VK_ACCESS_TRANSFER_READ_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
        const VkBufferImageCopy copy = { .bufferOffset = 0, .bufferRowLength = 0, .bufferImageHeight = 0,
                                         .imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 }, .imageExtent = { kSize, kSize, 1 } };
        VN_ASYNC(vkCmdCopyImageToBuffer, cb, target, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, buffer, 1, &copy);
        const VkMemoryBarrier host = { .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
                                       .dstAccessMask = VK_ACCESS_HOST_READ_BIT };
        Venus_vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &host, 0, 0, 0, 0);
        STEP("recording", !g_enc.overflow);
        STEP("vkEndCommandBuffer", Venus_vkEndCommandBuffer(cb) == VK_SUCCESS);
    }
    {
        const VkSubmitInfo si = { .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &cb };
        STEP("vkQueueSubmit", Venus_vkQueueSubmit((VkQueue)(void*)g_queue, 1, &si, fence) == VK_SUCCESS);
        STEP("vkWaitForFences", Venus_vkWaitForFences(dev, 1, &fence, VK_TRUE, UINT64_MAX) == VK_SUCCESS);
    }
    got[0] = *(const volatile uint32_t*)(pixels + 0);
    got[1] = *(const volatile uint32_t*)(pixels + (20u * kSize + 20u) * 4u);
    got[2] = *(const volatile uint32_t*)(pixels + (44u * kSize + 44u) * 4u);
    g_step = "pixels";
    passed = got[0] == kRed && got[1] == kBlue && got[2] == kGreen && !g_badHandle;
out:
    snprintf(line, sizeof line, "[GPU] Venus: self-test %s (%s): pixels %08x %08x %08x, want %08x %08x %08x; %u slow replies\n",
             passed ? "passed" : "FAILED", g_step, (unsigned)got[0], (unsigned)got[1], (unsigned)got[2], kRed, kBlue, kGreen,
             (unsigned)g_slowReplies);
    gpu_log(line);
    /* everything goes again: the shared device keeps nothing of the test */
    Venus_vkDestroyFence(dev, fence, 0);
    Venus_vkDestroyCommandPool(dev, cmdPool, 0);
    Venus_vkDestroyDescriptorPool(dev, pool, 0);
    Venus_vkDestroyPipeline(dev, pipe, 0);
    Venus_vkDestroyPipelineLayout(dev, pipeLayout, 0);
    Venus_vkDestroyDescriptorSetLayout(dev, setLayout, 0);
    Venus_vkDestroySampler(dev, sampler, 0);
    Venus_vkDestroyShaderModule(dev, vert, 0);
    Venus_vkDestroyShaderModule(dev, frag, 0);
    Venus_vkDestroyFramebuffer(dev, fb, 0);
    Venus_vkDestroyRenderPass(dev, pass, 0);
    Venus_vkDestroyImageView(dev, layerView, 0);
    Venus_vkDestroyImageView(dev, targetView, 0);
    if (buffer) { VN_ASYNC(vkDestroyBuffer, dev, buffer, 0); free_slot(buffer); }
    Venus_vkDestroyImage(dev, layer, 0);
    Venus_vkDestroyImage(dev, target, 0);
    Venus_vkFreeMemory(dev, bufferMem, 0);
    Venus_vkFreeMemory(dev, layerMem, 0);
    Venus_vkFreeMemory(dev, targetMem, 0);
    flush(0);
}

void Venus_Start(void) {
    uint32_t f = VirtioGpu_Features();
    if (!(f & 1u) || !(f & 8u) || !(f & 16u)) return;                  /* 3D, blob resources, context init */
    if (!setup() || !open_instance()) return;
    if (!open_device()) { gpu_log("[GPU] Venus: no device on the host's GPU\n"); return; }
    gpu_log("[GPU] Venus: device and queue open on the host's GPU\n");
    self_test();
}

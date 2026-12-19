/*
 * venus.c - Vulkan through the host: Venus over virtio-gpu.
 *
 * Venus serializes Vulkan calls into command streams (VK_EXT_command_serialization) that the host's renderer (virglrenderer's vkr)
 * runs on the host's Vulkan driver; replies come back in a reply stream in host memory the guest maps. The encoders and decoders are
 * venus-protocol's own (MIT), cut down to the calls used here by scripts/mkvenus.pl into src/Vulkan/vn_protocol.h; this file gives
 * them what they expect of their surroundings (vn_cs_encoder / vn_cs_decoder / handle ids) and sends the streams with SUBMIT_3D.
 *
 * Handles: a Venus object is a VnObject, whose id the guest chooses; a VkImage (or any handle) here points at one.
 * Calls with a reply rewind the reply stream first and are fenced, so the device answers once the host has run them; calls without
 * one are batched and go with the next call that has one, or with a flush.
 *
 * Stage 3 (Venus_Start): context, reply stream, instance, the host's GPU, a device and queue; then a self-test drawing on the host -
 * clear, render pass with ClearAttachments, QuickDraw's composite shaders through a real pipeline with a sampled image, a copy into a
 * buffer whose memory is exported as a blob and mapped into the guest - and the pixels read back are checked.
 */
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include "assert.h"
#include "vulkan/vulkan_core.h"
#include "Platform/x86_64/virtio_gpu.h"
#include "Platform/x86_64/venus.h"
#include "Platform/include/serial.h"
#include "MemoryMgr/PhysicalPages.h"
#include "stdio.h"

/* ---- what the generated code expects ---- */
struct vn_cs_encoder { uint8_t* buf; size_t len, cap; bool overflow; };
struct vn_cs_decoder { const volatile uint8_t* p; size_t pos, len; bool fatal; };
typedef struct { uint64_t id; } VnObject;

static bool g_badHandle;                         /* a reply named an object other than the one asked about */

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
    const VnObject* o = *handle;
    return o ? o->id : 0;
}
static inline void vn_cs_handle_store_id(void** handle, uint64_t id, VkObjectType type) {
    (void)type;
    const VnObject* o = *handle;
    if (!o || o->id != id) g_badHandle = true;
}

#include "Vulkan/vn_protocol.h"

/* ---- the transport ---- */
#define kCtxVenus        1u                 /* the context id */
#define kCapsetVenus     4u
#define kReplyResource   0x10000u           /* resource ids above the 2D scanouts' */
#define kReplySize       65536u
#define kStreamPages     16u                /* the command stream: 64 KiB */
#define kWindowAlign     65536u
#define kMarker          0xEEEEEEEEu        /* in the reply stream until a reply is written over it */

static struct vn_cs_encoder g_enc;
static struct vn_cs_decoder g_dec;
static volatile uint8_t* g_window;          /* the host-visible window; the reply stream at its start */
static uint64_t g_windowLen, g_windowNext = kReplySize;
static uint32_t g_nextResource = kReplyResource + 1;
static uint64_t g_fence, g_nextId = 1;
static size_t g_replyLen;
static uint32_t g_slowReplies;              /* replies that were not there when the fenced submission was answered */

static void gpu_log(const char* line) { serial_puts(line); }

static bool flush(uint64_t fence) {                                    /* send what is batched */
    if (!g_enc.len) return true;
    bool ok = !g_enc.overflow && VirtioGpu_Submit3D(kCtxVenus, g_enc.buf, (uint32_t)g_enc.len, fence) == 0x1100;
    g_enc.len = 0; g_enc.overflow = false;
    return ok;
}
static bool room(size_t size) {                                         /* room for `size` more bytes, flushing if needed */
    if (g_enc.len + size > g_enc.cap && !flush(0)) return false;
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
    g_dec = (struct vn_cs_decoder){ g_window, 0, g_replyLen, !(sent && there) };
    return sent && there;
}

#define VN_RESULT(cmd, ...)                                                                                                         \
    (begin_reply(vn_sizeof_##cmd(__VA_ARGS__), vn_sizeof_##cmd##_reply(__VA_ARGS__))                                             \
         ? (vn_encode_##cmd(&g_enc, VK_COMMAND_GENERATE_REPLY_BIT_EXT, __VA_ARGS__),                                              \
            wait_reply() ? vn_decode_##cmd##_reply(&g_dec, __VA_ARGS__) : VK_ERROR_DEVICE_LOST)                                     \
         : VK_ERROR_OUT_OF_HOST_MEMORY)
#define VN_VOID(cmd, ...)                                                                                                           \
    (begin_reply(vn_sizeof_##cmd(__VA_ARGS__), vn_sizeof_##cmd##_reply(__VA_ARGS__)) &&                                           \
     (vn_encode_##cmd(&g_enc, VK_COMMAND_GENERATE_REPLY_BIT_EXT, __VA_ARGS__), wait_reply()) &&                                   \
     (vn_decode_##cmd##_reply(&g_dec, __VA_ARGS__), !g_dec.fatal))
#define VN_ASYNC(cmd, ...) (room(vn_sizeof_##cmd(__VA_ARGS__)) && (vn_encode_##cmd(&g_enc, 0, __VA_ARGS__), true))

/* ---- objects ---- */
#define kMaxObjects 64u
static VnObject g_objects[kMaxObjects];
static uint32_t g_objectCount;

static void* new_object(void) {                                         /* a guest-chosen id for an object about to be created */
    if (g_objectCount >= kMaxObjects) return 0;
    VnObject* o = &g_objects[g_objectCount++];
    o->id = g_nextId++;
    return o;
}

/* ---- the context ---- */
static bool command(void* q, uint32_t len, uint32_t want) {
    uint32_t r[8];
    return VirtioGpu_Command(q, len, r, sizeof r) == want;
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
    if (!g_window || g_windowLen < kReplySize) { gpu_log("[GPU] Venus: no host-visible window to read replies in\n"); return false; }
    g_enc.buf = (uint8_t*)(uintptr_t)PhysPages_Alloc(kStreamPages);
    g_enc.cap = g_enc.buf ? kStreamPages * PHYS_PAGE_SIZE : 0;
    if (!g_enc.buf) { gpu_log("[GPU] Venus: no memory for the command stream\n"); return false; }
    const VkCommandStreamDescriptionMESA stream = { .resourceId = kReplyResource, .offset = 0, .size = kReplySize };
    if (!VN_ASYNC(vkSetReplyCommandStreamMESA, &stream) || !flush(0)) { gpu_log("[GPU] Venus: the reply stream could not be set\n"); return false; }
    return true;
}

/* Device memory the guest can see: the memory exported as a mappable blob and mapped into the host-visible window. */
static volatile uint8_t* map_memory(VkDeviceMemory memory, uint64_t size, uint32_t* resource) {
    uint64_t at = (g_windowNext + kWindowAlign - 1) & ~(uint64_t)(kWindowAlign - 1);
    if (at + size > g_windowLen || !flush(0)) return 0;
    uint32_t q[16];
    memset(q, 0, sizeof q);
    uint64_t blob = ((const VnObject*)(const void*)memory)->id;
    q[0] = 0x10C; q[4] = kCtxVenus; q[6] = g_nextResource; q[7] = 2 /* HOST3D */; q[8] = 1 /* MAPPABLE */;   /* RESOURCE_CREATE_BLOB */
    q[10] = (uint32_t)blob; q[11] = (uint32_t)(blob >> 32); q[12] = (uint32_t)size; q[13] = (uint32_t)(size >> 32);
    if (!command(q, 56, 0x1100)) return 0;
    memset(q, 0, sizeof q);
    q[0] = 0x208; q[4] = kCtxVenus; q[6] = g_nextResource; q[8] = (uint32_t)at; q[9] = (uint32_t)(at >> 32);   /* RESOURCE_MAP_BLOB */
    if (!command(q, 40, 0x1106)) return 0;
    *resource = g_nextResource++;
    g_windowNext = at + size;
    return g_window + at;
}
static void unmap_memory(uint32_t resource) {
    uint32_t q[8];
    memset(q, 0, sizeof q);
    q[0] = 0x209; q[4] = kCtxVenus; q[6] = resource; command(q, 32, 0x1100);                  /* RESOURCE_UNMAP_BLOB */
    memset(q, 0, sizeof q);
    q[0] = 0x102; q[6] = resource; command(q, 32, 0x1100);                                    /* RESOURCE_UNREF */
}

/* ---- the host's GPU ---- */
static VkInstance g_instance;
static VkPhysicalDevice g_physical;
static VkDevice g_device;
static VkQueue g_queue;
static uint32_t g_queueFamily;
static VkPhysicalDeviceMemoryProperties g_memory;

static const char* device_type(VkPhysicalDeviceType t) {
    static const char* const k[] = { "other", "integrated", "discrete", "virtual", "CPU" };
    return (uint32_t)t <= 4u ? k[t] : "?";
}

static bool open_instance(void) {
    char line[200];
    /* no extensions named: the Venus ones are the protocol's, not the host driver's (naming them gives EXTENSION_NOT_PRESENT) */
    const VkApplicationInfo app = { .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO, .pApplicationName = "LazarusOS", .applicationVersion = 1,
                                    .pEngineName = "QuickDraw", .engineVersion = 1, .apiVersion = VK_API_VERSION_1_1 };
    const VkInstanceCreateInfo info = { .sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, .pApplicationInfo = &app };
    g_instance = new_object();
    VkResult r = VN_RESULT(vkCreateInstance, &info, 0, &g_instance);
    snprintf(line, sizeof line, "[GPU] Venus: vkCreateInstance on the host: result %d\n", (int)r);
    gpu_log(line);
    if (r != VK_SUCCESS) return false;

    uint32_t count = 0;
    r = VN_RESULT(vkEnumeratePhysicalDevices, g_instance, &count, 0);
    snprintf(line, sizeof line, "[GPU] Venus: %u physical device(s) on the host\n", (unsigned)count);
    gpu_log(line);
    if (r != VK_SUCCESS || !count) return false;
    VkPhysicalDevice all[4];
    if (count > 4) count = 4;
    for (uint32_t i = 0; i < count; i++) all[i] = new_object();
    r = VN_RESULT(vkEnumeratePhysicalDevices, g_instance, &count, all);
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
    g_physical = all[0];
    return true;
}

static bool open_device(void) {
    char line[200];
    uint32_t families = 0;
    VkQueueFamilyProperties qf[8];
    if (!VN_VOID(vkGetPhysicalDeviceQueueFamilyProperties, g_physical, &families, 0)) return false;
    if (families > 8) families = 8;
    if (!VN_VOID(vkGetPhysicalDeviceQueueFamilyProperties, g_physical, &families, qf)) return false;
    g_queueFamily = UINT32_MAX;
    for (uint32_t i = 0; i < families && g_queueFamily == UINT32_MAX; i++)
        if (qf[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) g_queueFamily = i;
    if (g_queueFamily == UINT32_MAX) { gpu_log("[GPU] Venus: the host's GPU has no graphics queue\n"); return false; }
    if (!VN_VOID(vkGetPhysicalDeviceMemoryProperties, g_physical, &g_memory)) return false;
    VkFormatProperties fp;
    if (!VN_VOID(vkGetPhysicalDeviceFormatProperties, g_physical, VK_FORMAT_B8G8R8A8_UNORM, &fp)) return false;
    snprintf(line, sizeof line, "[GPU] Venus: %u queue families (graphics: %u), %u memory types, B8G8R8A8 optimal features 0x%x\n",
             (unsigned)families, (unsigned)g_queueFamily, (unsigned)g_memory.memoryTypeCount, (unsigned)fp.optimalTilingFeatures);
    gpu_log(line);

    const float priority = 1.0f;
    const VkDeviceQueueCreateInfo queue = { .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, .queueFamilyIndex = g_queueFamily,
                                            .queueCount = 1, .pQueuePriorities = &priority };
    const VkDeviceCreateInfo info = { .sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, .queueCreateInfoCount = 1, .pQueueCreateInfos = &queue };
    g_device = new_object();
    VkResult r = VN_RESULT(vkCreateDevice, g_physical, &info, 0, &g_device);
    if (r != VK_SUCCESS) { snprintf(line, sizeof line, "[GPU] Venus: vkCreateDevice: result %d\n", (int)r); gpu_log(line); return false; }
    /* the host's renderer wants vkGetDeviceQueue2 naming the ring (1 and up) the queue's fences signal on */
    const VkDeviceQueueTimelineInfoMESA timeline = { .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_TIMELINE_INFO_MESA, .ringIdx = 1 };
    const VkDeviceQueueInfo2 qi = { .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_INFO_2, .pNext = &timeline, .queueFamilyIndex = g_queueFamily };
    g_queue = new_object();
    return VN_ASYNC(vkGetDeviceQueue2, g_device, &qi, &g_queue);
}

static uint32_t memory_type(uint32_t bits, VkMemoryPropertyFlags want) {
    for (uint32_t i = 0; i < g_memory.memoryTypeCount; i++)
        if ((bits & (1u << i)) && (g_memory.memoryTypes[i].propertyFlags & want) == want) return i;
    return UINT32_MAX;
}

/* ---- the self-test ---- */
#define kSize 64u                                    /* the target image, kSize x kSize B8G8R8A8 */
#define kRed   0xFFFF0000u                           /* the pixels as they lie in memory: B, G, R, A */
#define kBlue  0xFF0000FFu
#define kGreen 0xFF00FF00u

#include "gen/qd_composite_spv.h"

typedef struct { int32_t rect[4]; int32_t target[2]; int32_t offset[2]; float opacity; uint32_t flags; } Layer;   /* composite.glsl */

static bool image(VkImage* img, VkDeviceMemory* mem, uint32_t size, VkImageUsageFlags usage) {
    const VkImageCreateInfo info = { .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = VK_IMAGE_TYPE_2D,
                                     .format = VK_FORMAT_B8G8R8A8_UNORM, .extent = { size, size, 1 }, .mipLevels = 1, .arrayLayers = 1,
                                     .samples = VK_SAMPLE_COUNT_1_BIT, .tiling = VK_IMAGE_TILING_OPTIMAL, .usage = usage,
                                     .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED };
    *img = new_object();
    if (VN_RESULT(vkCreateImage, g_device, &info, 0, img) != VK_SUCCESS) return false;
    VkMemoryRequirements req;
    if (!VN_VOID(vkGetImageMemoryRequirements, g_device, *img, &req)) return false;
    uint32_t type = memory_type(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (type == UINT32_MAX) type = memory_type(req.memoryTypeBits, 0);
    const VkMemoryAllocateInfo alloc = { .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = req.size, .memoryTypeIndex = type };
    *mem = new_object();
    if (VN_RESULT(vkAllocateMemory, g_device, &alloc, 0, mem) != VK_SUCCESS) return false;
    return VN_RESULT(vkBindImageMemory, g_device, *img, *mem, 0) == VK_SUCCESS;
}

static void barrier(VkCommandBuffer cb, VkImage img, VkImageLayout from, VkImageLayout to, VkAccessFlags srcAccess, VkAccessFlags dstAccess,
                    VkPipelineStageFlags srcStage, VkPipelineStageFlags dstStage) {
    const VkImageMemoryBarrier b = { .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, .srcAccessMask = srcAccess, .dstAccessMask = dstAccess,
                                     .oldLayout = from, .newLayout = to, .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                                     .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .image = img,
                                     .subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 } };
    VN_ASYNC(vkCmdPipelineBarrier, cb, srcStage, dstStage, 0, 0, 0, 0, 0, 1, &b);
}

static const char* g_step = "start";                 /* the step that failed, for the log */
#define STEP(name, ok) do { g_step = (name); if (!(ok)) goto out; } while (0)

static void self_test(void) {
    char line[200];
    bool passed = false;
    uint32_t got[3] = { 0, 0, 0 };
    uint32_t resource = 0;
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

    STEP("target image", image(&target, &targetMem, kSize, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
                                                         VK_IMAGE_USAGE_TRANSFER_DST_BIT));
    STEP("layer image", image(&layer, &layerMem, 8, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT));
    {   /* the readback buffer, in host-visible memory the guest maps */
        const VkBufferCreateInfo info = { .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = kSize * kSize * 4,
                                          .usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT, .sharingMode = VK_SHARING_MODE_EXCLUSIVE };
        buffer = new_object();
        STEP("vkCreateBuffer", VN_RESULT(vkCreateBuffer, g_device, &info, 0, &buffer) == VK_SUCCESS);
        VkMemoryRequirements req;
        STEP("vkGetBufferMemoryRequirements", VN_VOID(vkGetBufferMemoryRequirements, g_device, buffer, &req));
        uint32_t type = memory_type(req.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        STEP("host-visible memory type", type != UINT32_MAX);
        uint64_t size = (req.size + 4095u) & ~4095ull;
        const VkMemoryAllocateInfo alloc = { .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = size, .memoryTypeIndex = type };
        bufferMem = new_object();
        STEP("vkAllocateMemory (host-visible)", VN_RESULT(vkAllocateMemory, g_device, &alloc, 0, &bufferMem) == VK_SUCCESS);
        STEP("vkBindBufferMemory", VN_RESULT(vkBindBufferMemory, g_device, buffer, bufferMem, 0) == VK_SUCCESS);
        STEP("map the buffer's memory", (pixels = map_memory(bufferMem, size, &resource)) != 0);
        for (uint32_t i = 0; i < kSize * kSize * 4; i++) pixels[i] = 0x5A;    /* so a copy that never happened is seen */
    }
    {
        const VkImageViewCreateInfo info = { .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = target, .viewType = VK_IMAGE_VIEW_TYPE_2D,
                                             .format = VK_FORMAT_B8G8R8A8_UNORM, .subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 } };
        targetView = new_object();
        STEP("vkCreateImageView", VN_RESULT(vkCreateImageView, g_device, &info, 0, &targetView) == VK_SUCCESS);
        VkImageViewCreateInfo li = info;
        li.image = layer;
        layerView = new_object();
        STEP("vkCreateImageView (layer)", VN_RESULT(vkCreateImageView, g_device, &li, 0, &layerView) == VK_SUCCESS);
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
        pass = new_object();
        STEP("vkCreateRenderPass", VN_RESULT(vkCreateRenderPass, g_device, &info, 0, &pass) == VK_SUCCESS);
        const VkFramebufferCreateInfo fi = { .sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO, .renderPass = pass, .attachmentCount = 1,
                                             .pAttachments = &targetView, .width = kSize, .height = kSize, .layers = 1 };
        fb = new_object();
        STEP("vkCreateFramebuffer", VN_RESULT(vkCreateFramebuffer, g_device, &fi, 0, &fb) == VK_SUCCESS);
    }
    {   /* QuickDraw's composite pipeline: a sampled layer blended over the target */
        const VkShaderModuleCreateInfo vi = { .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = kQDCompositeVert_size, .pCode = kQDCompositeVert };
        const VkShaderModuleCreateInfo fi = { .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = kQDCompositeFrag_size, .pCode = kQDCompositeFrag };
        vert = new_object(); frag = new_object();
        STEP("vkCreateShaderModule", VN_RESULT(vkCreateShaderModule, g_device, &vi, 0, &vert) == VK_SUCCESS &&
                                     VN_RESULT(vkCreateShaderModule, g_device, &fi, 0, &frag) == VK_SUCCESS);
        const VkSamplerCreateInfo si = { .sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO, .magFilter = VK_FILTER_NEAREST, .minFilter = VK_FILTER_NEAREST,
                                         .addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, .addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
                                         .addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, .maxLod = 0.0f };
        sampler = new_object();
        STEP("vkCreateSampler", VN_RESULT(vkCreateSampler, g_device, &si, 0, &sampler) == VK_SUCCESS);
        const VkDescriptorSetLayoutBinding binding = { 0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, 0 };
        const VkDescriptorSetLayoutCreateInfo dl = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .bindingCount = 1, .pBindings = &binding };
        setLayout = new_object();
        STEP("vkCreateDescriptorSetLayout", VN_RESULT(vkCreateDescriptorSetLayout, g_device, &dl, 0, &setLayout) == VK_SUCCESS);
        const VkPushConstantRange range = { VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(Layer) };
        const VkPipelineLayoutCreateInfo pl = { .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 1, .pSetLayouts = &setLayout,
                                                .pushConstantRangeCount = 1, .pPushConstantRanges = &range };
        pipeLayout = new_object();
        STEP("vkCreatePipelineLayout", VN_RESULT(vkCreatePipelineLayout, g_device, &pl, 0, &pipeLayout) == VK_SUCCESS);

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
        pipe = new_object();
        STEP("vkCreateGraphicsPipelines", VN_RESULT(vkCreateGraphicsPipelines, g_device, 0, 1, &gi, 0, &pipe) == VK_SUCCESS);

        const VkDescriptorPoolSize ps = { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1 };
        const VkDescriptorPoolCreateInfo dp = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
                                                .flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT, .maxSets = 1, .poolSizeCount = 1, .pPoolSizes = &ps };
        pool = new_object();
        STEP("vkCreateDescriptorPool", VN_RESULT(vkCreateDescriptorPool, g_device, &dp, 0, &pool) == VK_SUCCESS);
        const VkDescriptorSetAllocateInfo da = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, .descriptorPool = pool,
                                                 .descriptorSetCount = 1, .pSetLayouts = &setLayout };
        set = new_object();
        STEP("vkAllocateDescriptorSets", VN_RESULT(vkAllocateDescriptorSets, g_device, &da, &set) == VK_SUCCESS);
        const VkDescriptorImageInfo ii = { sampler, layerView, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
        const VkWriteDescriptorSet w = { .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = set, .dstBinding = 0, .descriptorCount = 1,
                                         .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .pImageInfo = &ii };
        STEP("vkUpdateDescriptorSets", VN_ASYNC(vkUpdateDescriptorSets, g_device, 1, &w, 0, 0));
    }
    {
        const VkCommandPoolCreateInfo cp = { .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
                                             .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT, .queueFamilyIndex = g_queueFamily };
        cmdPool = new_object();
        STEP("vkCreateCommandPool", VN_RESULT(vkCreateCommandPool, g_device, &cp, 0, &cmdPool) == VK_SUCCESS);
        const VkCommandBufferAllocateInfo ca = { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, .commandPool = cmdPool,
                                                 .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY, .commandBufferCount = 1 };
        cb = new_object();
        STEP("vkAllocateCommandBuffers", VN_RESULT(vkAllocateCommandBuffers, g_device, &ca, &cb) == VK_SUCCESS);
        const VkFenceCreateInfo fi = { .sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO };
        fence = new_object();
        STEP("vkCreateFence", VN_RESULT(vkCreateFence, g_device, &fi, 0, &fence) == VK_SUCCESS);
    }
    {   /* record: clear red, a blue ClearAttachments square, the green layer composited, copied out */
        const VkCommandBufferBeginInfo bi = { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT };
        STEP("vkBeginCommandBuffer", VN_RESULT(vkBeginCommandBuffer, cb, &bi) == VK_SUCCESS);
        const VkImageSubresourceRange all = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
        const VkClearColorValue red = { .float32 = { 1.0f, 0.0f, 0.0f, 1.0f } }, green = { .float32 = { 0.0f, 1.0f, 0.0f, 1.0f } };
        barrier(cb, target, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0, VK_ACCESS_TRANSFER_WRITE_BIT,
                VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
        barrier(cb, layer, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0, VK_ACCESS_TRANSFER_WRITE_BIT,
                VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
        VN_ASYNC(vkCmdClearColorImage, cb, target, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &red, 1, &all);
        VN_ASYNC(vkCmdClearColorImage, cb, layer, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &green, 1, &all);
        barrier(cb, target, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_ACCESS_TRANSFER_WRITE_BIT,
                VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT);
        barrier(cb, layer, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_ACCESS_TRANSFER_WRITE_BIT,
                VK_ACCESS_SHADER_READ_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
        const VkRenderPassBeginInfo rb = { .sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, .renderPass = pass, .framebuffer = fb,
                                           .renderArea = { { 0, 0 }, { kSize, kSize } } };
        VN_ASYNC(vkCmdBeginRenderPass, cb, &rb, VK_SUBPASS_CONTENTS_INLINE);
        const VkClearAttachment ca = { VK_IMAGE_ASPECT_COLOR_BIT, 0, { .color = { .float32 = { 0.0f, 0.0f, 1.0f, 1.0f } } } };
        const VkClearRect cr = { { { 16, 16 }, { 16, 16 } }, 0, 1 };
        VN_ASYNC(vkCmdClearAttachments, cb, 1, &ca, 1, &cr);
        VN_ASYNC(vkCmdBindPipeline, cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
        VN_ASYNC(vkCmdBindDescriptorSets, cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeLayout, 0, 1, &set, 0, 0);
        const VkViewport vp = { 0.0f, 0.0f, (float)kSize, (float)kSize, 0.0f, 1.0f };
        const VkRect2D sc = { { 0, 0 }, { kSize, kSize } };
        VN_ASYNC(vkCmdSetViewport, cb, 0, 1, &vp);
        VN_ASYNC(vkCmdSetScissor, cb, 0, 1, &sc);
        const Layer l = { { 40, 40, 48, 48 }, { (int32_t)kSize, (int32_t)kSize }, { 40, 40 }, 1.0f, 0 };
        VN_ASYNC(vkCmdPushConstants, cb, pipeLayout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof l, &l);
        VN_ASYNC(vkCmdDraw, cb, 6, 1, 0, 0);
        VN_ASYNC(vkCmdEndRenderPass, cb);
        barrier(cb, target, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                VK_ACCESS_TRANSFER_READ_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
        const VkBufferImageCopy copy = { .bufferOffset = 0, .bufferRowLength = 0, .bufferImageHeight = 0,
                                         .imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 }, .imageExtent = { kSize, kSize, 1 } };
        VN_ASYNC(vkCmdCopyImageToBuffer, cb, target, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, buffer, 1, &copy);
        const VkMemoryBarrier host = { .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
                                       .dstAccessMask = VK_ACCESS_HOST_READ_BIT };
        VN_ASYNC(vkCmdPipelineBarrier, cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &host, 0, 0, 0, 0);
        STEP("recording", !g_enc.overflow);
        STEP("vkEndCommandBuffer", VN_RESULT(vkEndCommandBuffer, cb) == VK_SUCCESS);
    }
    {
        const VkSubmitInfo si = { .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &cb };
        STEP("vkQueueSubmit", VN_RESULT(vkQueueSubmit, g_queue, 1, &si, fence) == VK_SUCCESS);
        VkResult r = VK_NOT_READY;                                     /* vkWaitForFences would hold the host's renderer: poll instead */
        for (uint32_t i = 0; i < 100000 && r == VK_NOT_READY; i++) r = VN_RESULT(vkGetFenceStatus, g_device, fence);
        STEP("the fence", r == VK_SUCCESS);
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
    /* everything goes again: the device keeps nothing of the test */
    if (fence) VN_ASYNC(vkDestroyFence, g_device, fence, 0);
    if (cmdPool) VN_ASYNC(vkDestroyCommandPool, g_device, cmdPool, 0);
    if (pool) VN_ASYNC(vkDestroyDescriptorPool, g_device, pool, 0);
    if (pipe) VN_ASYNC(vkDestroyPipeline, g_device, pipe, 0);
    if (pipeLayout) VN_ASYNC(vkDestroyPipelineLayout, g_device, pipeLayout, 0);
    if (setLayout) VN_ASYNC(vkDestroyDescriptorSetLayout, g_device, setLayout, 0);
    if (sampler) VN_ASYNC(vkDestroySampler, g_device, sampler, 0);
    if (vert) VN_ASYNC(vkDestroyShaderModule, g_device, vert, 0);
    if (frag) VN_ASYNC(vkDestroyShaderModule, g_device, frag, 0);
    if (fb) VN_ASYNC(vkDestroyFramebuffer, g_device, fb, 0);
    if (pass) VN_ASYNC(vkDestroyRenderPass, g_device, pass, 0);
    if (layerView) VN_ASYNC(vkDestroyImageView, g_device, layerView, 0);
    if (targetView) VN_ASYNC(vkDestroyImageView, g_device, targetView, 0);
    if (buffer) VN_ASYNC(vkDestroyBuffer, g_device, buffer, 0);
    if (layer) VN_ASYNC(vkDestroyImage, g_device, layer, 0);
    if (target) VN_ASYNC(vkDestroyImage, g_device, target, 0);
    if (resource) unmap_memory(resource);
    if (bufferMem) VN_ASYNC(vkFreeMemory, g_device, bufferMem, 0);
    if (layerMem) VN_ASYNC(vkFreeMemory, g_device, layerMem, 0);
    if (targetMem) VN_ASYNC(vkFreeMemory, g_device, targetMem, 0);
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

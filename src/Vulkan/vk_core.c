/*
 * vk_core.c - Vulkan 1.0 entry points on the CPU device (see include/vulkan/vk_lazarus.h)
 *
 * The CPU device keeps Vulkan's model exactly where it matters for what comes later: commands are recorded into a command buffer and
 * only run at vkQueueSubmit, images live in device memory bound to them, and completion is a fence. Execution is in submission order
 * on the calling CPU, so a fence is signalled by the time vkQueueSubmit returns and pipeline barriers have nothing to wait for. A GPU
 * driver replaces exactly the recording/execution half; callers do not change.
 *
 * Images are stored linearly (row after row), whatever tiling is asked for, so vkGetImageSubresourceLayout is meaningful for both.
 */
#include "vulkan/vk_lazarus.h"
#include "MemoryMgr/MemoryManager.h"
#include "System71StdLib.h"
#include "Platform/include/boot.h"
#include <stdio.h>
#include <string.h>

#define LZVK_MAGIC 0x4C5A564Bu      /* 'LZVK': a dispatchable handle the caller did not make up */

typedef enum { LZVK_CLEAR, LZVK_COPY, LZVK_BLIT, LZVK_CLEAR_RECT } lzvk_op_t;   /* CLEAR_RECT: part of an image, from a render pass */

typedef struct {
    lzvk_op_t op;
    VkImage src, dst;
    VkClearColorValue color;
    VkImageCopy copy;
    VkImageBlit blit;
    VkRect2D rect;
} lzvk_cmd_t;

struct VkInstance_T       { uint32_t magic; };
struct VkPhysicalDevice_T { uint32_t magic; };
struct VkQueue_T          { uint32_t magic; };
struct VkDevice_T         { uint32_t magic; struct VkQueue_T queue; };
struct VkDeviceMemory_T   { uint8_t *data; VkDeviceSize size; VkBool32 imported; };   /* imported: the caller's memory, not ours to free */
struct VkImage_T          { VkFormat format; uint32_t width, height, bpp; VkDeviceSize row_pitch, size; uint8_t *pixels; };
struct VkFence_T          { VkBool32 signaled; };
struct VkCommandPool_T    { uint32_t family; };
struct VkImageView_T      { VkImage image; };
struct VkRenderPass_T     { VkFormat format; VkAttachmentLoadOp load; };
struct VkFramebuffer_T    { VkRenderPass pass; VkImageView view; uint32_t width, height; };
struct VkCommandBuffer_T  { uint32_t magic; lzvk_cmd_t *cmds; uint32_t count, cap; VkBool32 recording, failed; VkFramebuffer fb; };

static struct VkPhysicalDevice_T g_cpu = { LZVK_MAGIC };

static void *lzvk_alloc(size_t n) { return (void *)NewPtrClear((Size)n); }
static void lzvk_free(void *p) { if (p) DisposePtr((Ptr)p); }

/* Bytes per pixel of the formats the CPU device stores; 0 = not supported. */
static uint32_t lzvk_bpp(VkFormat f) {
    switch (f) {
        case VK_FORMAT_B8G8R8A8_UNORM:
        case VK_FORMAT_R8G8B8A8_UNORM:
            return 4;
        default:
            return 0;
    }
}

/* ---- instance and physical device ---------------------------------------------------------------------------------------------- */

VkResult vkCreateInstance(const VkInstanceCreateInfo *pCreateInfo, const VkAllocationCallbacks *pAllocator, VkInstance *pInstance) {
    (void)pAllocator;
    if (!pCreateInfo || !pInstance) return VK_ERROR_INITIALIZATION_FAILED;
    if (pCreateInfo->enabledLayerCount) return VK_ERROR_LAYER_NOT_PRESENT;
    if (pCreateInfo->enabledExtensionCount) return VK_ERROR_EXTENSION_NOT_PRESENT;
    struct VkInstance_T *inst = lzvk_alloc(sizeof *inst);
    if (!inst) return VK_ERROR_OUT_OF_HOST_MEMORY;
    inst->magic = LZVK_MAGIC;
    *pInstance = inst;
    return VK_SUCCESS;
}

void vkDestroyInstance(VkInstance instance, const VkAllocationCallbacks *pAllocator) {
    (void)pAllocator;
    if (instance && instance->magic == LZVK_MAGIC) { instance->magic = 0; lzvk_free(instance); }
}

VkResult vkEnumeratePhysicalDevices(VkInstance instance, uint32_t *pPhysicalDeviceCount, VkPhysicalDevice *pPhysicalDevices) {
    if (!instance || instance->magic != LZVK_MAGIC || !pPhysicalDeviceCount) return VK_ERROR_INITIALIZATION_FAILED;
    if (!pPhysicalDevices) { *pPhysicalDeviceCount = 1; return VK_SUCCESS; }
    if (*pPhysicalDeviceCount < 1) return VK_INCOMPLETE;
    pPhysicalDevices[0] = &g_cpu;
    *pPhysicalDeviceCount = 1;
    return VK_SUCCESS;
}

void vkGetPhysicalDeviceProperties(VkPhysicalDevice physicalDevice, VkPhysicalDeviceProperties *pProperties) {
    (void)physicalDevice;
    if (!pProperties) return;
    memset(pProperties, 0, sizeof *pProperties);
    pProperties->apiVersion = VK_API_VERSION_1_0;
    pProperties->driverVersion = VK_MAKE_API_VERSION(0, 0, 1, 0);
    pProperties->vendorID = 0;                                          /* no PCI vendor: a software device */
    pProperties->deviceType = VK_PHYSICAL_DEVICE_TYPE_CPU;
    strncpy(pProperties->deviceName, "LazarusOS CPU device", VK_MAX_PHYSICAL_DEVICE_NAME_SIZE - 1);
    VkPhysicalDeviceLimits *l = &pProperties->limits;
    l->maxImageDimension1D = 8192;
    l->maxImageDimension2D = 8192;
    l->maxImageArrayLayers = 1;
    l->maxMemoryAllocationCount = 4096;
    l->bufferImageGranularity = 1;
    l->maxFramebufferWidth = 8192;
    l->maxFramebufferHeight = 8192;
    l->maxFramebufferLayers = 1;
    l->optimalBufferCopyOffsetAlignment = 1;
    l->optimalBufferCopyRowPitchAlignment = 1;
    l->nonCoherentAtomSize = 1;
    l->minMemoryMapAlignment = 16;
}

void vkGetPhysicalDeviceQueueFamilyProperties(VkPhysicalDevice physicalDevice, uint32_t *pCount, VkQueueFamilyProperties *pProps) {
    (void)physicalDevice;
    if (!pCount) return;
    if (!pProps) { *pCount = 1; return; }
    if (*pCount < 1) return;
    memset(pProps, 0, sizeof *pProps);
    pProps->queueFlags = VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT | VK_QUEUE_TRANSFER_BIT;
    pProps->queueCount = 1;
    pProps->minImageTransferGranularity = (VkExtent3D){ 1, 1, 1 };
    *pCount = 1;
}

void vkGetPhysicalDeviceMemoryProperties(VkPhysicalDevice physicalDevice, VkPhysicalDeviceMemoryProperties *pMemoryProperties) {
    (void)physicalDevice;
    if (!pMemoryProperties) return;
    memset(pMemoryProperties, 0, sizeof *pMemoryProperties);
    pMemoryProperties->memoryTypeCount = 1;                             /* system RAM: the CPU's own memory is all of these at once */
    pMemoryProperties->memoryTypes[0].propertyFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT | VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                                      VK_MEMORY_PROPERTY_HOST_COHERENT_BIT | VK_MEMORY_PROPERTY_HOST_CACHED_BIT;
    pMemoryProperties->memoryTypes[0].heapIndex = 0;
    pMemoryProperties->memoryHeapCount = 1;
    pMemoryProperties->memoryHeaps[0].size = (VkDeviceSize)hal_get_memory_size();
    pMemoryProperties->memoryHeaps[0].flags = VK_MEMORY_HEAP_DEVICE_LOCAL_BIT;
}

void vkGetPhysicalDeviceFormatProperties(VkPhysicalDevice physicalDevice, VkFormat format, VkFormatProperties *pFormatProperties) {
    (void)physicalDevice;
    if (!pFormatProperties) return;
    memset(pFormatProperties, 0, sizeof *pFormatProperties);
    if (!lzvk_bpp(format)) return;
    VkFormatFeatureFlags f = VK_FORMAT_FEATURE_TRANSFER_SRC_BIT | VK_FORMAT_FEATURE_TRANSFER_DST_BIT |
                             VK_FORMAT_FEATURE_BLIT_SRC_BIT | VK_FORMAT_FEATURE_BLIT_DST_BIT;
    pFormatProperties->linearTilingFeatures = f;
    pFormatProperties->optimalTilingFeatures = f;
}

/* ---- device extensions --------------------------------------------------------------------------------------------------------
 * VK_EXT_external_memory_host lets memory that already exists (the desktop surface, the firmware framebuffer) become device memory,
 * so an image can be put over it without a copy. On Vulkan 1.0 it needs VK_KHR_external_memory as well. */

static const char *const g_dev_ext[] = { VK_KHR_EXTERNAL_MEMORY_EXTENSION_NAME, VK_EXT_EXTERNAL_MEMORY_HOST_EXTENSION_NAME };
static const uint32_t g_dev_ext_ver[] = { VK_KHR_EXTERNAL_MEMORY_SPEC_VERSION, VK_EXT_EXTERNAL_MEMORY_HOST_SPEC_VERSION };
#define LZVK_DEV_EXT_COUNT 2u

VkResult vkEnumerateDeviceExtensionProperties(VkPhysicalDevice physicalDevice, const char *pLayerName, uint32_t *pPropertyCount,
                                              VkExtensionProperties *pProperties) {
    (void)physicalDevice;
    if (pLayerName) return VK_ERROR_LAYER_NOT_PRESENT;
    if (!pPropertyCount) return VK_ERROR_INITIALIZATION_FAILED;
    if (!pProperties) { *pPropertyCount = LZVK_DEV_EXT_COUNT; return VK_SUCCESS; }
    uint32_t n = *pPropertyCount < LZVK_DEV_EXT_COUNT ? *pPropertyCount : LZVK_DEV_EXT_COUNT;
    for (uint32_t i = 0; i < n; i++) {
        memset(&pProperties[i], 0, sizeof pProperties[i]);
        strncpy(pProperties[i].extensionName, g_dev_ext[i], VK_MAX_EXTENSION_NAME_SIZE - 1);
        pProperties[i].specVersion = g_dev_ext_ver[i];
    }
    *pPropertyCount = n;
    return n < LZVK_DEV_EXT_COUNT ? VK_INCOMPLETE : VK_SUCCESS;
}

static bool lzvk_dev_ext_known(const char *name) {
    for (uint32_t i = 0; i < LZVK_DEV_EXT_COUNT; i++) if (name && strcmp(name, g_dev_ext[i]) == 0) return true;
    return false;
}

VkResult vkGetMemoryHostPointerPropertiesEXT(VkDevice device, VkExternalMemoryHandleTypeFlagBits handleType, const void *pHostPointer,
                                             VkMemoryHostPointerPropertiesEXT *pMemoryHostPointerProperties) {
    (void)device;
    if (handleType != VK_EXTERNAL_MEMORY_HANDLE_TYPE_HOST_ALLOCATION_BIT_EXT || !pHostPointer || !pMemoryHostPointerProperties)
        return VK_ERROR_INVALID_EXTERNAL_HANDLE;
    pMemoryHostPointerProperties->memoryTypeBits = 1u;                   /* the CPU's memory type is the only one, and any RAM is it */
    return VK_SUCCESS;
}

/* ---- device and queue ---------------------------------------------------------------------------------------------------------- */

VkResult vkCreateDevice(VkPhysicalDevice physicalDevice, const VkDeviceCreateInfo *pCreateInfo, const VkAllocationCallbacks *pAllocator,
                        VkDevice *pDevice) {
    (void)pAllocator;
    if (physicalDevice != &g_cpu || !pCreateInfo || !pDevice) return VK_ERROR_INITIALIZATION_FAILED;
    for (uint32_t i = 0; i < pCreateInfo->enabledExtensionCount; i++)
        if (!lzvk_dev_ext_known(pCreateInfo->ppEnabledExtensionNames[i])) return VK_ERROR_EXTENSION_NOT_PRESENT;
    for (uint32_t i = 0; i < pCreateInfo->queueCreateInfoCount; i++) {
        const VkDeviceQueueCreateInfo *q = &pCreateInfo->pQueueCreateInfos[i];
        if (q->queueFamilyIndex != 0 || q->queueCount > 1) return VK_ERROR_INITIALIZATION_FAILED;
    }
    struct VkDevice_T *dev = lzvk_alloc(sizeof *dev);
    if (!dev) return VK_ERROR_OUT_OF_HOST_MEMORY;
    dev->magic = LZVK_MAGIC;
    dev->queue.magic = LZVK_MAGIC;
    *pDevice = dev;
    return VK_SUCCESS;
}

void vkDestroyDevice(VkDevice device, const VkAllocationCallbacks *pAllocator) {
    (void)pAllocator;
    if (device && device->magic == LZVK_MAGIC) { device->magic = 0; lzvk_free(device); }
}

void vkGetDeviceQueue(VkDevice device, uint32_t queueFamilyIndex, uint32_t queueIndex, VkQueue *pQueue) {
    if (!pQueue) return;
    *pQueue = (device && device->magic == LZVK_MAGIC && queueFamilyIndex == 0 && queueIndex == 0) ? &device->queue : VK_NULL_HANDLE;
}

VkResult vkDeviceWaitIdle(VkDevice device) { (void)device; return VK_SUCCESS; }        /* work is done when vkQueueSubmit returns */
VkResult vkQueueWaitIdle(VkQueue queue) { (void)queue; return VK_SUCCESS; }

/* ---- memory and images --------------------------------------------------------------------------------------------------------- */

VkResult vkAllocateMemory(VkDevice device, const VkMemoryAllocateInfo *pAllocateInfo, const VkAllocationCallbacks *pAllocator,
                          VkDeviceMemory *pMemory) {
    (void)device; (void)pAllocator;
    if (!pAllocateInfo || !pMemory || pAllocateInfo->memoryTypeIndex != 0 || !pAllocateInfo->allocationSize) return VK_ERROR_INITIALIZATION_FAILED;
    const VkImportMemoryHostPointerInfoEXT *import = NULL;
    for (const VkBaseInStructure *n = (const VkBaseInStructure *)pAllocateInfo->pNext; n; n = n->pNext)
        if (n->sType == VK_STRUCTURE_TYPE_IMPORT_MEMORY_HOST_POINTER_INFO_EXT) import = (const VkImportMemoryHostPointerInfoEXT *)n;
    struct VkDeviceMemory_T *m = lzvk_alloc(sizeof *m);
    if (!m) return VK_ERROR_OUT_OF_HOST_MEMORY;
    if (import) {
        if (import->handleType != VK_EXTERNAL_MEMORY_HANDLE_TYPE_HOST_ALLOCATION_BIT_EXT || !import->pHostPointer) {
            lzvk_free(m);
            return VK_ERROR_INVALID_EXTERNAL_HANDLE;
        }
        m->data = (uint8_t *)import->pHostPointer;
        m->size = pAllocateInfo->allocationSize;
        m->imported = VK_TRUE;
        *pMemory = m;
        return VK_SUCCESS;
    }
    m->data = lzvk_alloc((size_t)pAllocateInfo->allocationSize);
    if (!m->data) { lzvk_free(m); return VK_ERROR_OUT_OF_DEVICE_MEMORY; }
    m->size = pAllocateInfo->allocationSize;
    *pMemory = m;
    return VK_SUCCESS;
}

void vkFreeMemory(VkDevice device, VkDeviceMemory memory, const VkAllocationCallbacks *pAllocator) {
    (void)device; (void)pAllocator;
    if (!memory) return;
    if (!memory->imported) lzvk_free(memory->data);
    lzvk_free(memory);
}

VkResult vkMapMemory(VkDevice device, VkDeviceMemory memory, VkDeviceSize offset, VkDeviceSize size, VkMemoryMapFlags flags, void **ppData) {
    (void)device; (void)size; (void)flags;
    if (!memory || !ppData || offset >= memory->size) return VK_ERROR_MEMORY_MAP_FAILED;
    *ppData = memory->data + offset;
    return VK_SUCCESS;
}

void vkUnmapMemory(VkDevice device, VkDeviceMemory memory) { (void)device; (void)memory; }   /* always mapped: it is RAM */

VkResult vkCreateImage(VkDevice device, const VkImageCreateInfo *pCreateInfo, const VkAllocationCallbacks *pAllocator, VkImage *pImage) {
    (void)device; (void)pAllocator;
    if (!pCreateInfo || !pImage) return VK_ERROR_INITIALIZATION_FAILED;
    uint32_t bpp = lzvk_bpp(pCreateInfo->format);
    if (!bpp) return VK_ERROR_FORMAT_NOT_SUPPORTED;
    if (pCreateInfo->imageType != VK_IMAGE_TYPE_2D || pCreateInfo->mipLevels != 1 || pCreateInfo->arrayLayers != 1 ||
        pCreateInfo->samples != VK_SAMPLE_COUNT_1_BIT || pCreateInfo->extent.depth != 1 ||
        !pCreateInfo->extent.width || !pCreateInfo->extent.height || pCreateInfo->extent.width > 8192 || pCreateInfo->extent.height > 8192)
        return VK_ERROR_FORMAT_NOT_SUPPORTED;
    struct VkImage_T *img = lzvk_alloc(sizeof *img);
    if (!img) return VK_ERROR_OUT_OF_HOST_MEMORY;
    img->format = pCreateInfo->format;
    img->width = pCreateInfo->extent.width;
    img->height = pCreateInfo->extent.height;
    img->bpp = bpp;
    img->row_pitch = (VkDeviceSize)img->width * bpp;
    img->size = img->row_pitch * img->height;
    *pImage = img;
    return VK_SUCCESS;
}

void vkDestroyImage(VkDevice device, VkImage image, const VkAllocationCallbacks *pAllocator) {
    (void)device; (void)pAllocator;
    lzvk_free(image);
}

void vkGetImageMemoryRequirements(VkDevice device, VkImage image, VkMemoryRequirements *pMemoryRequirements) {
    (void)device;
    if (!image || !pMemoryRequirements) return;
    pMemoryRequirements->size = image->size;
    pMemoryRequirements->alignment = 16;
    pMemoryRequirements->memoryTypeBits = 1u;
}

VkResult vkBindImageMemory(VkDevice device, VkImage image, VkDeviceMemory memory, VkDeviceSize memoryOffset) {
    (void)device;
    if (!image || !memory || memoryOffset + image->size > memory->size) return VK_ERROR_OUT_OF_DEVICE_MEMORY;
    image->pixels = memory->data + memoryOffset;
    return VK_SUCCESS;
}

void vkGetImageSubresourceLayout(VkDevice device, VkImage image, const VkImageSubresource *pSubresource, VkSubresourceLayout *pLayout) {
    (void)device; (void)pSubresource;
    if (!image || !pLayout) return;
    pLayout->offset = 0;
    pLayout->size = image->size;
    pLayout->rowPitch = image->row_pitch;
    pLayout->arrayPitch = image->size;
    pLayout->depthPitch = image->size;
}

/* ---- command pools and buffers ------------------------------------------------------------------------------------------------- */

VkResult vkCreateCommandPool(VkDevice device, const VkCommandPoolCreateInfo *pCreateInfo, const VkAllocationCallbacks *pAllocator,
                             VkCommandPool *pCommandPool) {
    (void)device; (void)pAllocator;
    if (!pCreateInfo || !pCommandPool || pCreateInfo->queueFamilyIndex != 0) return VK_ERROR_INITIALIZATION_FAILED;
    struct VkCommandPool_T *pool = lzvk_alloc(sizeof *pool);
    if (!pool) return VK_ERROR_OUT_OF_HOST_MEMORY;
    pool->family = 0;
    *pCommandPool = pool;
    return VK_SUCCESS;
}

void vkDestroyCommandPool(VkDevice device, VkCommandPool commandPool, const VkAllocationCallbacks *pAllocator) {
    (void)device; (void)pAllocator;
    lzvk_free(commandPool);     /* command buffers are freed with vkFreeCommandBuffers before this (the caller's job, as in Vulkan) */
}

VkResult vkAllocateCommandBuffers(VkDevice device, const VkCommandBufferAllocateInfo *pAllocateInfo, VkCommandBuffer *pCommandBuffers) {
    (void)device;
    if (!pAllocateInfo || !pCommandBuffers || pAllocateInfo->level != VK_COMMAND_BUFFER_LEVEL_PRIMARY) return VK_ERROR_INITIALIZATION_FAILED;
    for (uint32_t i = 0; i < pAllocateInfo->commandBufferCount; i++) {
        struct VkCommandBuffer_T *cb = lzvk_alloc(sizeof *cb);
        if (!cb) {
            for (uint32_t k = 0; k < i; k++) { lzvk_free(pCommandBuffers[k]); pCommandBuffers[k] = VK_NULL_HANDLE; }
            return VK_ERROR_OUT_OF_HOST_MEMORY;
        }
        cb->magic = LZVK_MAGIC;
        pCommandBuffers[i] = cb;
    }
    return VK_SUCCESS;
}

void vkFreeCommandBuffers(VkDevice device, VkCommandPool commandPool, uint32_t commandBufferCount, const VkCommandBuffer *pCommandBuffers) {
    (void)device; (void)commandPool;
    for (uint32_t i = 0; pCommandBuffers && i < commandBufferCount; i++) {
        VkCommandBuffer cb = pCommandBuffers[i];
        if (!cb || cb->magic != LZVK_MAGIC) continue;
        cb->magic = 0;
        lzvk_free(cb->cmds);
        lzvk_free(cb);
    }
}

VkResult vkResetCommandBuffer(VkCommandBuffer commandBuffer, VkCommandBufferResetFlags flags) {
    (void)flags;
    if (!commandBuffer || commandBuffer->magic != LZVK_MAGIC) return VK_ERROR_INITIALIZATION_FAILED;
    commandBuffer->count = 0;
    commandBuffer->fb = VK_NULL_HANDLE;
    commandBuffer->recording = VK_FALSE;
    commandBuffer->failed = VK_FALSE;
    return VK_SUCCESS;
}

VkResult vkBeginCommandBuffer(VkCommandBuffer commandBuffer, const VkCommandBufferBeginInfo *pBeginInfo) {
    (void)pBeginInfo;
    VkResult r = vkResetCommandBuffer(commandBuffer, 0);                /* beginning resets implicitly */
    if (r == VK_SUCCESS) commandBuffer->recording = VK_TRUE;
    return r;
}

VkResult vkEndCommandBuffer(VkCommandBuffer commandBuffer) {
    if (!commandBuffer || commandBuffer->magic != LZVK_MAGIC || !commandBuffer->recording) return VK_ERROR_INITIALIZATION_FAILED;
    commandBuffer->recording = VK_FALSE;
    return commandBuffer->failed ? VK_ERROR_OUT_OF_HOST_MEMORY : VK_SUCCESS;   /* a recording that ran out of memory is reported here */
}

static lzvk_cmd_t *lzvk_record(VkCommandBuffer cb) {
    if (!cb || cb->magic != LZVK_MAGIC || !cb->recording || cb->failed) return NULL;
    if (cb->count == cb->cap) {
        uint32_t cap = cb->cap ? cb->cap * 2 : 16;
        lzvk_cmd_t *grown = lzvk_alloc((size_t)cap * sizeof *grown);
        if (!grown) { cb->failed = VK_TRUE; return NULL; }
        if (cb->cmds) { memcpy(grown, cb->cmds, (size_t)cb->count * sizeof *grown); lzvk_free(cb->cmds); }
        cb->cmds = grown;
        cb->cap = cap;
    }
    lzvk_cmd_t *c = &cb->cmds[cb->count++];
    memset(c, 0, sizeof *c);
    return c;
}

void vkCmdClearColorImage(VkCommandBuffer commandBuffer, VkImage image, VkImageLayout imageLayout, const VkClearColorValue *pColor,
                          uint32_t rangeCount, const VkImageSubresourceRange *pRanges) {
    (void)imageLayout; (void)rangeCount; (void)pRanges;            /* one mip, one layer: every range is the whole image */
    lzvk_cmd_t *c = lzvk_record(commandBuffer);
    if (!c || !pColor) return;
    c->op = LZVK_CLEAR;
    c->dst = image;
    c->color = *pColor;
}

void vkCmdCopyImage(VkCommandBuffer commandBuffer, VkImage srcImage, VkImageLayout srcImageLayout, VkImage dstImage,
                    VkImageLayout dstImageLayout, uint32_t regionCount, const VkImageCopy *pRegions) {
    (void)srcImageLayout; (void)dstImageLayout;
    for (uint32_t i = 0; pRegions && i < regionCount; i++) {
        lzvk_cmd_t *c = lzvk_record(commandBuffer);
        if (!c) return;
        c->op = LZVK_COPY; c->src = srcImage; c->dst = dstImage; c->copy = pRegions[i];
    }
}

void vkCmdBlitImage(VkCommandBuffer commandBuffer, VkImage srcImage, VkImageLayout srcImageLayout, VkImage dstImage,
                    VkImageLayout dstImageLayout, uint32_t regionCount, const VkImageBlit *pRegions, VkFilter filter) {
    (void)srcImageLayout; (void)dstImageLayout; (void)filter;      /* nearest for now: QuickDraw's own scaling is nearest too */
    for (uint32_t i = 0; pRegions && i < regionCount; i++) {
        lzvk_cmd_t *c = lzvk_record(commandBuffer);
        if (!c) return;
        c->op = LZVK_BLIT; c->src = srcImage; c->dst = dstImage; c->blit = pRegions[i];
    }
}

void vkCmdPipelineBarrier(VkCommandBuffer commandBuffer, VkPipelineStageFlags srcStageMask, VkPipelineStageFlags dstStageMask,
                          VkDependencyFlags dependencyFlags, uint32_t memoryBarrierCount, const VkMemoryBarrier *pMemoryBarriers,
                          uint32_t bufferMemoryBarrierCount, const VkBufferMemoryBarrier *pBufferMemoryBarriers,
                          uint32_t imageMemoryBarrierCount, const VkImageMemoryBarrier *pImageMemoryBarriers) {
    /* Commands run one after another on one CPU and images are always linear: there is nothing to wait for or to convert. */
    (void)commandBuffer; (void)srcStageMask; (void)dstStageMask; (void)dependencyFlags; (void)memoryBarrierCount; (void)pMemoryBarriers;
    (void)bufferMemoryBarrierCount; (void)pBufferMemoryBarriers; (void)imageMemoryBarrierCount; (void)pImageMemoryBarriers;
}

/* ---- image views, render passes, framebuffers ----------------------------------------------------------------------------------
 * Enough of the render-pass model for clears: one colour attachment, one subpass. vkCmdClearAttachments is how Vulkan fills rectangles
 * of an attachment without a pipeline; drawing with pipelines and shaders is a later stage. */

VkResult vkCreateImageView(VkDevice device, const VkImageViewCreateInfo *pCreateInfo, const VkAllocationCallbacks *pAllocator, VkImageView *pView) {
    (void)device; (void)pAllocator;
    if (!pCreateInfo || !pView || !pCreateInfo->image || pCreateInfo->viewType != VK_IMAGE_VIEW_TYPE_2D) return VK_ERROR_INITIALIZATION_FAILED;
    if (pCreateInfo->format != pCreateInfo->image->format) return VK_ERROR_FORMAT_NOT_SUPPORTED;
    struct VkImageView_T *v = lzvk_alloc(sizeof *v);
    if (!v) return VK_ERROR_OUT_OF_HOST_MEMORY;
    v->image = pCreateInfo->image;
    *pView = v;
    return VK_SUCCESS;
}

void vkDestroyImageView(VkDevice device, VkImageView imageView, const VkAllocationCallbacks *pAllocator) {
    (void)device; (void)pAllocator;
    lzvk_free(imageView);
}

VkResult vkCreateRenderPass(VkDevice device, const VkRenderPassCreateInfo *pCreateInfo, const VkAllocationCallbacks *pAllocator,
                            VkRenderPass *pRenderPass) {
    (void)device; (void)pAllocator;
    if (!pCreateInfo || !pRenderPass || pCreateInfo->attachmentCount != 1 || pCreateInfo->subpassCount != 1) return VK_ERROR_INITIALIZATION_FAILED;
    const VkSubpassDescription *sp = &pCreateInfo->pSubpasses[0];
    if (sp->colorAttachmentCount != 1 || sp->pDepthStencilAttachment || sp->inputAttachmentCount) return VK_ERROR_FEATURE_NOT_PRESENT;
    if (!lzvk_bpp(pCreateInfo->pAttachments[0].format)) return VK_ERROR_FORMAT_NOT_SUPPORTED;
    struct VkRenderPass_T *rp = lzvk_alloc(sizeof *rp);
    if (!rp) return VK_ERROR_OUT_OF_HOST_MEMORY;
    rp->format = pCreateInfo->pAttachments[0].format;
    rp->load = pCreateInfo->pAttachments[0].loadOp;
    *pRenderPass = rp;
    return VK_SUCCESS;
}

void vkDestroyRenderPass(VkDevice device, VkRenderPass renderPass, const VkAllocationCallbacks *pAllocator) {
    (void)device; (void)pAllocator;
    lzvk_free(renderPass);
}

VkResult vkCreateFramebuffer(VkDevice device, const VkFramebufferCreateInfo *pCreateInfo, const VkAllocationCallbacks *pAllocator,
                             VkFramebuffer *pFramebuffer) {
    (void)device; (void)pAllocator;
    if (!pCreateInfo || !pFramebuffer || pCreateInfo->attachmentCount != 1 || !pCreateInfo->pAttachments || !pCreateInfo->renderPass)
        return VK_ERROR_INITIALIZATION_FAILED;
    VkImageView v = pCreateInfo->pAttachments[0];
    if (!v || !v->image || pCreateInfo->width > v->image->width || pCreateInfo->height > v->image->height || pCreateInfo->layers != 1)
        return VK_ERROR_INITIALIZATION_FAILED;
    struct VkFramebuffer_T *fb = lzvk_alloc(sizeof *fb);
    if (!fb) return VK_ERROR_OUT_OF_HOST_MEMORY;
    fb->pass = pCreateInfo->renderPass;
    fb->view = v;
    fb->width = pCreateInfo->width;
    fb->height = pCreateInfo->height;
    *pFramebuffer = fb;
    return VK_SUCCESS;
}

void vkDestroyFramebuffer(VkDevice device, VkFramebuffer framebuffer, const VkAllocationCallbacks *pAllocator) {
    (void)device; (void)pAllocator;
    lzvk_free(framebuffer);
}

static void lzvk_record_clear_rect(VkCommandBuffer cb, const VkRect2D *r, const VkClearColorValue *color) {
    if (!cb->fb) return;
    lzvk_cmd_t *c = lzvk_record(cb);
    if (!c) return;
    c->op = LZVK_CLEAR_RECT;
    c->dst = cb->fb->view->image;
    c->color = *color;
    c->rect = *r;
    /* a render pass draws inside its framebuffer only */
    if (c->rect.offset.x < 0) { c->rect.extent.width = (uint32_t)((int32_t)c->rect.extent.width + c->rect.offset.x); c->rect.offset.x = 0; }
    if (c->rect.offset.y < 0) { c->rect.extent.height = (uint32_t)((int32_t)c->rect.extent.height + c->rect.offset.y); c->rect.offset.y = 0; }
    if ((uint32_t)c->rect.offset.x + c->rect.extent.width > cb->fb->width) c->rect.extent.width = cb->fb->width - (uint32_t)c->rect.offset.x;
    if ((uint32_t)c->rect.offset.y + c->rect.extent.height > cb->fb->height) c->rect.extent.height = cb->fb->height - (uint32_t)c->rect.offset.y;
}

void vkCmdBeginRenderPass(VkCommandBuffer commandBuffer, const VkRenderPassBeginInfo *pRenderPassBegin, VkSubpassContents contents) {
    (void)contents;
    if (!commandBuffer || commandBuffer->magic != LZVK_MAGIC || !pRenderPassBegin || !pRenderPassBegin->framebuffer) return;
    commandBuffer->fb = pRenderPassBegin->framebuffer;
    if (pRenderPassBegin->framebuffer->pass->load == VK_ATTACHMENT_LOAD_OP_CLEAR && pRenderPassBegin->clearValueCount >= 1)
        lzvk_record_clear_rect(commandBuffer, &pRenderPassBegin->renderArea, &pRenderPassBegin->pClearValues[0].color);
}

void vkCmdEndRenderPass(VkCommandBuffer commandBuffer) {
    if (commandBuffer && commandBuffer->magic == LZVK_MAGIC) commandBuffer->fb = VK_NULL_HANDLE;
}

void vkCmdClearAttachments(VkCommandBuffer commandBuffer, uint32_t attachmentCount, const VkClearAttachment *pAttachments,
                           uint32_t rectCount, const VkClearRect *pRects) {
    if (!commandBuffer || commandBuffer->magic != LZVK_MAGIC || !commandBuffer->fb) return;
    for (uint32_t a = 0; pAttachments && a < attachmentCount; a++) {
        if (!(pAttachments[a].aspectMask & VK_IMAGE_ASPECT_COLOR_BIT) || pAttachments[a].colorAttachment != 0) continue;
        for (uint32_t r = 0; pRects && r < rectCount; r++) lzvk_record_clear_rect(commandBuffer, &pRects[r].rect, &pAttachments[a].clearValue.color);
    }
}

/* ---- execution ----------------------------------------------------------------------------------------------------------------- */

static uint8_t lzvk_unorm8(float v) {
    if (!(v > 0.0f)) return 0;                                          /* also NaN */
    if (v >= 1.0f) return 255;
    return (uint8_t)(v * 255.0f + 0.5f);
}

/* A pixel's bytes in the image's format, from RGBA. */
static void lzvk_pack(VkFormat f, const uint8_t rgba[4], uint8_t out[4]) {
    if (f == VK_FORMAT_B8G8R8A8_UNORM) { out[0] = rgba[2]; out[1] = rgba[1]; out[2] = rgba[0]; out[3] = rgba[3]; }
    else { out[0] = rgba[0]; out[1] = rgba[1]; out[2] = rgba[2]; out[3] = rgba[3]; }
}

static void lzvk_unpack(VkFormat f, const uint8_t *px, uint8_t rgba[4]) {
    if (f == VK_FORMAT_B8G8R8A8_UNORM) { rgba[0] = px[2]; rgba[1] = px[1]; rgba[2] = px[0]; rgba[3] = px[3]; }
    else { rgba[0] = px[0]; rgba[1] = px[1]; rgba[2] = px[2]; rgba[3] = px[3]; }
}

static void lzvk_exec_clear(const lzvk_cmd_t *c) {
    VkImage d = c->dst;
    if (!d || !d->pixels) return;
    uint8_t rgba[4] = { lzvk_unorm8(c->color.float32[0]), lzvk_unorm8(c->color.float32[1]), lzvk_unorm8(c->color.float32[2]),
                        lzvk_unorm8(c->color.float32[3]) }, px[4];
    lzvk_pack(d->format, rgba, px);
    for (uint32_t y = 0; y < d->height; y++) {
        uint8_t *row = d->pixels + y * d->row_pitch;
        for (uint32_t x = 0; x < d->width; x++) memcpy(row + x * 4, px, 4);
    }
}

static void lzvk_exec_clear_rect(const lzvk_cmd_t *c) {
    VkImage d = c->dst;
    if (!d || !d->pixels || c->rect.offset.x < 0 || c->rect.offset.y < 0) return;
    uint32_t x0 = (uint32_t)c->rect.offset.x, y0 = (uint32_t)c->rect.offset.y, w = c->rect.extent.width, h = c->rect.extent.height;
    if (x0 >= d->width || y0 >= d->height) return;
    if (x0 + w > d->width) w = d->width - x0;
    if (y0 + h > d->height) h = d->height - y0;
    uint8_t rgba[4] = { lzvk_unorm8(c->color.float32[0]), lzvk_unorm8(c->color.float32[1]), lzvk_unorm8(c->color.float32[2]),
                        lzvk_unorm8(c->color.float32[3]) }, px[4];
    lzvk_pack(d->format, rgba, px);
    for (uint32_t y = 0; y < h; y++) {
        uint8_t *row = d->pixels + (y0 + y) * d->row_pitch + (VkDeviceSize)x0 * 4u;
        for (uint32_t x = 0; x < w; x++) memcpy(row + x * 4u, px, 4);
    }
}

static void lzvk_exec_copy(const lzvk_cmd_t *c) {
    VkImage s = c->src, d = c->dst;
    const VkImageCopy *r = &c->copy;
    if (!s || !d || !s->pixels || !d->pixels || s->bpp != d->bpp || r->srcOffset.x < 0 || r->srcOffset.y < 0 || r->dstOffset.x < 0 ||
        r->dstOffset.y < 0) return;
    uint32_t sx = (uint32_t)r->srcOffset.x, sy = (uint32_t)r->srcOffset.y, dx = (uint32_t)r->dstOffset.x, dy = (uint32_t)r->dstOffset.y;
    uint32_t w = r->extent.width, h = r->extent.height;
    if (sx + w > s->width || sy + h > s->height || dx + w > d->width || dy + h > d->height) return;   /* out of bounds: invalid usage */
    for (uint32_t y = 0; y < h; y++)
        memmove(d->pixels + (dy + y) * d->row_pitch + dx * d->bpp, s->pixels + (sy + y) * s->row_pitch + sx * s->bpp, (size_t)w * s->bpp);
}

static int32_t lzvk_clamp(int32_t v, int32_t lo, int32_t hi) { return v < lo ? lo : (v > hi ? hi : v); }

static void lzvk_exec_blit(const lzvk_cmd_t *c) {
    VkImage s = c->src, d = c->dst;
    if (!s || !d || !s->pixels || !d->pixels) return;
    const VkImageBlit *b = &c->blit;
    int32_t sx0 = b->srcOffsets[0].x, sy0 = b->srcOffsets[0].y, sx1 = b->srcOffsets[1].x, sy1 = b->srcOffsets[1].y;
    int32_t dx0 = b->dstOffsets[0].x, dy0 = b->dstOffsets[0].y, dx1 = b->dstOffsets[1].x, dy1 = b->dstOffsets[1].y;
    int32_t dw = dx1 - dx0, dh = dy1 - dy0, sw = sx1 - sx0, sh = sy1 - sy0;
    if (!dw || !dh || !sw || !sh) return;
    int32_t xs = dw > 0 ? 1 : -1, ys = dh > 0 ? 1 : -1;               /* reversed offsets mirror the image, as in Vulkan */
    int32_t adw = dw * xs, adh = dh * ys;
    for (int32_t j = 0; j < adh; j++) {
        int32_t ty = dy0 + j * ys + (ys < 0 ? -1 : 0);
        if (ty < 0 || ty >= (int32_t)d->height) continue;
        int32_t fy = lzvk_clamp(sy0 + (int32_t)(((int64_t)(2 * j + 1) * sh) / (2 * adh)), 0, (int32_t)s->height - 1);
        for (int32_t i = 0; i < adw; i++) {
            int32_t tx = dx0 + i * xs + (xs < 0 ? -1 : 0);
            if (tx < 0 || tx >= (int32_t)d->width) continue;
            int32_t fx = lzvk_clamp(sx0 + (int32_t)(((int64_t)(2 * i + 1) * sw) / (2 * adw)), 0, (int32_t)s->width - 1);
            uint8_t rgba[4];
            lzvk_unpack(s->format, s->pixels + (uint32_t)fy * s->row_pitch + (uint32_t)fx * s->bpp, rgba);
            lzvk_pack(d->format, rgba, d->pixels + (uint32_t)ty * d->row_pitch + (uint32_t)tx * d->bpp);
        }
    }
}

VkResult vkQueueSubmit(VkQueue queue, uint32_t submitCount, const VkSubmitInfo *pSubmits, VkFence fence) {
    if (!queue || queue->magic != LZVK_MAGIC) return VK_ERROR_DEVICE_LOST;
    for (uint32_t s = 0; pSubmits && s < submitCount; s++) {
        for (uint32_t i = 0; i < pSubmits[s].commandBufferCount; i++) {
            VkCommandBuffer cb = pSubmits[s].pCommandBuffers[i];
            if (!cb || cb->magic != LZVK_MAGIC || cb->recording) return VK_ERROR_DEVICE_LOST;
            for (uint32_t k = 0; k < cb->count; k++) {
                const lzvk_cmd_t *c = &cb->cmds[k];
                switch (c->op) {
                    case LZVK_CLEAR: lzvk_exec_clear(c); break;
                    case LZVK_COPY:  lzvk_exec_copy(c);  break;
                    case LZVK_BLIT:  lzvk_exec_blit(c);  break;
                    case LZVK_CLEAR_RECT: lzvk_exec_clear_rect(c); break;
                    default: break;
                }
            }
        }
    }
    if (fence) fence->signaled = VK_TRUE;
    return VK_SUCCESS;
}

/* ---- fences -------------------------------------------------------------------------------------------------------------------- */

VkResult vkCreateFence(VkDevice device, const VkFenceCreateInfo *pCreateInfo, const VkAllocationCallbacks *pAllocator, VkFence *pFence) {
    (void)device; (void)pAllocator;
    if (!pCreateInfo || !pFence) return VK_ERROR_INITIALIZATION_FAILED;
    struct VkFence_T *f = lzvk_alloc(sizeof *f);
    if (!f) return VK_ERROR_OUT_OF_HOST_MEMORY;
    f->signaled = (pCreateInfo->flags & VK_FENCE_CREATE_SIGNALED_BIT) ? VK_TRUE : VK_FALSE;
    *pFence = f;
    return VK_SUCCESS;
}

void vkDestroyFence(VkDevice device, VkFence fence, const VkAllocationCallbacks *pAllocator) {
    (void)device; (void)pAllocator;
    lzvk_free(fence);
}

VkResult vkGetFenceStatus(VkDevice device, VkFence fence) {
    (void)device;
    return (fence && fence->signaled) ? VK_SUCCESS : VK_NOT_READY;
}

VkResult vkResetFences(VkDevice device, uint32_t fenceCount, const VkFence *pFences) {
    (void)device;
    for (uint32_t i = 0; pFences && i < fenceCount; i++) if (pFences[i]) pFences[i]->signaled = VK_FALSE;
    return VK_SUCCESS;
}

VkResult vkWaitForFences(VkDevice device, uint32_t fenceCount, const VkFence *pFences, VkBool32 waitAll, uint64_t timeout) {
    (void)device; (void)timeout;                                        /* nothing is ever in flight: waiting cannot change the answer */
    uint32_t done = 0;
    for (uint32_t i = 0; pFences && i < fenceCount; i++) if (pFences[i] && pFences[i]->signaled) done++;
    if (waitAll ? done == fenceCount : done > 0) return VK_SUCCESS;
    return VK_TIMEOUT;
}

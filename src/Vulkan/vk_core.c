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
#include "vk_spirv.h"
#include "vk_venus.h"
#include "MemoryMgr/MemoryManager.h"
#include "System71StdLib.h"
#include "Platform/include/boot.h"
#include <stdio.h>
#include <string.h>

#define LZVK_MAGIC 0x4C5A564Bu      /* 'LZVK': a dispatchable handle the caller did not make up */

typedef enum { LZVK_CLEAR, LZVK_COPY, LZVK_BLIT, LZVK_CLEAR_RECT, LZVK_DRAW } lzvk_op_t;   /* CLEAR_RECT: part of an image, from a render pass */

typedef struct {
    lzvk_op_t op;
    VkImage src, dst;
    VkClearColorValue color;
    VkImageCopy copy;
    VkImageBlit blit;
    VkRect2D rect;
    struct lzvk_draw *draw;         /* LZVK_DRAW: the state the draw was recorded with */
} lzvk_cmd_t;

#define LZVK_PUSH_MAX 128u
#define LZVK_MAX_SETS 4u            /* descriptor sets a pipeline layout can have */
#define LZVK_MAX_BINDINGS 8u        /* bindings in one set */
struct lzvk_draw {
    VkPipeline pipeline;
    VkFramebuffer fb;
    VkViewport viewport;
    VkRect2D scissor;
    uint32_t vertex_count, instance_count, first_vertex, first_instance;
    uint8_t push[LZVK_PUSH_MAX];
    VkDescriptorSet sets[LZVK_MAX_SETS];
};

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
struct VkShaderModule_T   { uint32_t *code; size_t words; };
struct VkPipelineLayout_T { uint32_t push_size, set_count; };
struct VkPipeline_T       { lzspv_module *vs, *fs; char vs_entry[32], fs_entry[32]; VkBool32 logic, dyn_viewport, dyn_scissor;
                            VkLogicOp op; VkColorComponentFlags write_mask; VkViewport viewport; VkRect2D scissor;
                            VkPipelineColorBlendAttachmentState blend; float blend_constants[4];
                            uint32_t set_count; };                                    /* the descriptor sets its layout declares */
struct VkCommandBuffer_T  { uint32_t magic; lzvk_cmd_t *cmds; uint32_t count, cap; VkBool32 recording, failed; VkFramebuffer fb;
                            VkPipeline pipeline; VkViewport viewport; VkRect2D scissor; uint8_t push[LZVK_PUSH_MAX];
                            VkDescriptorSet sets[LZVK_MAX_SETS]; };
struct VkSampler_T        { uint32_t magic; };       /* images are read with texelFetch only, where the sampler's state does not apply */
struct VkDescriptorSetLayout_T { uint32_t count; uint32_t binding[LZVK_MAX_BINDINGS]; };
struct VkDescriptorSet_T  { struct VkDescriptorSet_T *next; VkDescriptorSetLayout layout; VkImageView view[LZVK_MAX_BINDINGS]; };   /* view[i]: layout->binding[i] */
struct VkDescriptorPool_T { uint32_t max_sets, used; VkBool32 free_ok; struct VkDescriptorSet_T *sets; };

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
    /* the CPU device, then the host's GPU through Venus when virtio-gpu offers it */
    VkPhysicalDevice all[2] = { &g_cpu, Venus_PhysicalDevice() };
    uint32_t have = all[1] ? 2u : 1u, n = 0;
    if (!pPhysicalDevices) { *pPhysicalDeviceCount = have; return VK_SUCCESS; }
    for (; n < have && n < *pPhysicalDeviceCount; n++) pPhysicalDevices[n] = all[n];
    *pPhysicalDeviceCount = n;
    return n < have ? VK_INCOMPLETE : VK_SUCCESS;
}

void vkGetPhysicalDeviceProperties(VkPhysicalDevice physicalDevice, VkPhysicalDeviceProperties *pProperties) {
    if (Venus_Owns(physicalDevice)) { Venus_vkGetPhysicalDeviceProperties(physicalDevice, pProperties); return; }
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

void vkGetPhysicalDeviceFeatures(VkPhysicalDevice physicalDevice, VkPhysicalDeviceFeatures *pFeatures) {
    if (Venus_Owns(physicalDevice)) { Venus_vkGetPhysicalDeviceFeatures(physicalDevice, pFeatures); return; }
    (void)physicalDevice;
    if (!pFeatures) return;
    memset(pFeatures, 0, sizeof *pFeatures);
    pFeatures->logicOp = VK_TRUE;                                       /* QuickDraw's XOR/OR/BIC transfer modes are logic ops */
}

void vkGetPhysicalDeviceQueueFamilyProperties(VkPhysicalDevice physicalDevice, uint32_t *pCount, VkQueueFamilyProperties *pProps) {
    if (Venus_Owns(physicalDevice)) { Venus_vkGetPhysicalDeviceQueueFamilyProperties(physicalDevice, pCount, pProps); return; }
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
    if (Venus_Owns(physicalDevice)) { Venus_vkGetPhysicalDeviceMemoryProperties(physicalDevice, pMemoryProperties); return; }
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
    if (Venus_Owns(physicalDevice)) { Venus_vkGetPhysicalDeviceFormatProperties(physicalDevice, format, pFormatProperties); return; }
    (void)physicalDevice;
    if (!pFormatProperties) return;
    memset(pFormatProperties, 0, sizeof *pFormatProperties);
    if (!lzvk_bpp(format)) return;
    VkFormatFeatureFlags f = VK_FORMAT_FEATURE_TRANSFER_SRC_BIT | VK_FORMAT_FEATURE_TRANSFER_DST_BIT |
                             VK_FORMAT_FEATURE_BLIT_SRC_BIT | VK_FORMAT_FEATURE_BLIT_DST_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT |
                             VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT | VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BLEND_BIT;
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
    if (Venus_Owns(physicalDevice)) return Venus_vkEnumerateDeviceExtensionProperties(physicalDevice, pLayerName, pPropertyCount, pProperties);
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
    if (Venus_Owns(device)) return Venus_vkGetMemoryHostPointerPropertiesEXT(device, handleType, pHostPointer, pMemoryHostPointerProperties);
    (void)device;
    if (handleType != VK_EXTERNAL_MEMORY_HANDLE_TYPE_HOST_ALLOCATION_BIT_EXT || !pHostPointer || !pMemoryHostPointerProperties)
        return VK_ERROR_INVALID_EXTERNAL_HANDLE;
    pMemoryHostPointerProperties->memoryTypeBits = 1u;                   /* the CPU's memory type is the only one, and any RAM is it */
    return VK_SUCCESS;
}

/* ---- device and queue ---------------------------------------------------------------------------------------------------------- */

VkResult vkCreateDevice(VkPhysicalDevice physicalDevice, const VkDeviceCreateInfo *pCreateInfo, const VkAllocationCallbacks *pAllocator,
                        VkDevice *pDevice) {
    if (Venus_Owns(physicalDevice)) return Venus_vkCreateDevice(physicalDevice, pCreateInfo, pAllocator, pDevice);
    (void)pAllocator;
    if (physicalDevice != &g_cpu || !pCreateInfo || !pDevice) return VK_ERROR_INITIALIZATION_FAILED;
    for (uint32_t i = 0; i < pCreateInfo->enabledExtensionCount; i++)
        if (!lzvk_dev_ext_known(pCreateInfo->ppEnabledExtensionNames[i])) return VK_ERROR_EXTENSION_NOT_PRESENT;
    if (pCreateInfo->pEnabledFeatures) {                                /* only logicOp is there to ask for */
        VkPhysicalDeviceFeatures want = *pCreateInfo->pEnabledFeatures;
        want.logicOp = VK_FALSE;
        VkPhysicalDeviceFeatures none;
        memset(&none, 0, sizeof none);
        if (memcmp(&want, &none, sizeof none)) return VK_ERROR_FEATURE_NOT_PRESENT;
    }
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
    if (Venus_Owns(device)) { Venus_vkDestroyDevice(device, pAllocator); return; }
    (void)pAllocator;
    if (device && device->magic == LZVK_MAGIC) { device->magic = 0; lzvk_free(device); }
}

void vkGetDeviceQueue(VkDevice device, uint32_t queueFamilyIndex, uint32_t queueIndex, VkQueue *pQueue) {
    if (Venus_Owns(device)) { Venus_vkGetDeviceQueue(device, queueFamilyIndex, queueIndex, pQueue); return; }
    if (!pQueue) return;
    *pQueue = (device && device->magic == LZVK_MAGIC && queueFamilyIndex == 0 && queueIndex == 0) ? &device->queue : VK_NULL_HANDLE;
}

VkResult vkDeviceWaitIdle(VkDevice device) {                     /* on the CPU device, work is done when vkQueueSubmit returns */
    if (Venus_Owns(device)) return Venus_vkDeviceWaitIdle(device);
    return VK_SUCCESS;
}
VkResult vkQueueWaitIdle(VkQueue queue) {
    if (Venus_Owns(queue)) return Venus_vkQueueWaitIdle(queue);
    return VK_SUCCESS;
}

/* ---- memory and images --------------------------------------------------------------------------------------------------------- */

VkResult vkAllocateMemory(VkDevice device, const VkMemoryAllocateInfo *pAllocateInfo, const VkAllocationCallbacks *pAllocator,
                          VkDeviceMemory *pMemory) {
    if (Venus_Owns(device)) return Venus_vkAllocateMemory(device, pAllocateInfo, pAllocator, pMemory);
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
    if (Venus_Owns(device)) { Venus_vkFreeMemory(device, memory, pAllocator); return; }
    (void)device; (void)pAllocator;
    if (!memory) return;
    if (!memory->imported) lzvk_free(memory->data);
    lzvk_free(memory);
}

VkResult vkMapMemory(VkDevice device, VkDeviceMemory memory, VkDeviceSize offset, VkDeviceSize size, VkMemoryMapFlags flags, void **ppData) {
    if (Venus_Owns(device)) return Venus_vkMapMemory(device, memory, offset, size, flags, ppData);
    (void)device; (void)size; (void)flags;
    if (!memory || !ppData || offset >= memory->size) return VK_ERROR_MEMORY_MAP_FAILED;
    *ppData = memory->data + offset;
    return VK_SUCCESS;
}

void vkUnmapMemory(VkDevice device, VkDeviceMemory memory) {      /* on the CPU device, always mapped: it is RAM */
    if (Venus_Owns(device)) { Venus_vkUnmapMemory(device, memory); return; }
    (void)memory;
}

VkResult vkCreateImage(VkDevice device, const VkImageCreateInfo *pCreateInfo, const VkAllocationCallbacks *pAllocator, VkImage *pImage) {
    if (Venus_Owns(device)) return Venus_vkCreateImage(device, pCreateInfo, pAllocator, pImage);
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
    if (Venus_Owns(device)) { Venus_vkDestroyImage(device, image, pAllocator); return; }
    (void)device; (void)pAllocator;
    lzvk_free(image);
}

void vkGetImageMemoryRequirements(VkDevice device, VkImage image, VkMemoryRequirements *pMemoryRequirements) {
    if (Venus_Owns(device)) { Venus_vkGetImageMemoryRequirements(device, image, pMemoryRequirements); return; }
    (void)device;
    if (!image || !pMemoryRequirements) return;
    pMemoryRequirements->size = image->size;
    pMemoryRequirements->alignment = 16;
    pMemoryRequirements->memoryTypeBits = 1u;
}

VkResult vkBindImageMemory(VkDevice device, VkImage image, VkDeviceMemory memory, VkDeviceSize memoryOffset) {
    if (Venus_Owns(device)) return Venus_vkBindImageMemory(device, image, memory, memoryOffset);
    (void)device;
    if (!image || !memory || memoryOffset + image->size > memory->size) return VK_ERROR_OUT_OF_DEVICE_MEMORY;
    image->pixels = memory->data + memoryOffset;
    return VK_SUCCESS;
}

void vkGetImageSubresourceLayout(VkDevice device, VkImage image, const VkImageSubresource *pSubresource, VkSubresourceLayout *pLayout) {
    if (Venus_Owns(device)) { Venus_vkGetImageSubresourceLayout(device, image, pSubresource, pLayout); return; }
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
    if (Venus_Owns(device)) return Venus_vkCreateCommandPool(device, pCreateInfo, pAllocator, pCommandPool);
    (void)device; (void)pAllocator;
    if (!pCreateInfo || !pCommandPool || pCreateInfo->queueFamilyIndex != 0) return VK_ERROR_INITIALIZATION_FAILED;
    struct VkCommandPool_T *pool = lzvk_alloc(sizeof *pool);
    if (!pool) return VK_ERROR_OUT_OF_HOST_MEMORY;
    pool->family = 0;
    *pCommandPool = pool;
    return VK_SUCCESS;
}

void vkDestroyCommandPool(VkDevice device, VkCommandPool commandPool, const VkAllocationCallbacks *pAllocator) {
    if (Venus_Owns(device)) { Venus_vkDestroyCommandPool(device, commandPool, pAllocator); return; }
    (void)device; (void)pAllocator;
    lzvk_free(commandPool);     /* command buffers are freed with vkFreeCommandBuffers before this (the caller's job, as in Vulkan) */
}

VkResult vkAllocateCommandBuffers(VkDevice device, const VkCommandBufferAllocateInfo *pAllocateInfo, VkCommandBuffer *pCommandBuffers) {
    if (Venus_Owns(device)) return Venus_vkAllocateCommandBuffers(device, pAllocateInfo, pCommandBuffers);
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
    if (Venus_Owns(device)) { Venus_vkFreeCommandBuffers(device, commandPool, commandBufferCount, pCommandBuffers); return; }
    (void)device; (void)commandPool;
    for (uint32_t i = 0; pCommandBuffers && i < commandBufferCount; i++) {
        VkCommandBuffer cb = pCommandBuffers[i];
        if (!cb || cb->magic != LZVK_MAGIC) continue;
        cb->magic = 0;
        for (uint32_t k = 0; k < cb->count; k++) lzvk_free(cb->cmds[k].draw);
        lzvk_free(cb->cmds);
        lzvk_free(cb);
    }
}

VkResult vkResetCommandBuffer(VkCommandBuffer commandBuffer, VkCommandBufferResetFlags flags) {
    if (Venus_Owns(commandBuffer)) return Venus_vkResetCommandBuffer(commandBuffer, flags);
    (void)flags;
    if (!commandBuffer || commandBuffer->magic != LZVK_MAGIC) return VK_ERROR_INITIALIZATION_FAILED;
    for (uint32_t i = 0; i < commandBuffer->count; i++) lzvk_free(commandBuffer->cmds[i].draw);
    commandBuffer->count = 0;
    commandBuffer->fb = VK_NULL_HANDLE;
    commandBuffer->pipeline = VK_NULL_HANDLE;
    commandBuffer->recording = VK_FALSE;
    memset(commandBuffer->sets, 0, sizeof commandBuffer->sets);      /* a new recording starts with nothing bound */
    commandBuffer->failed = VK_FALSE;
    return VK_SUCCESS;
}

VkResult vkBeginCommandBuffer(VkCommandBuffer commandBuffer, const VkCommandBufferBeginInfo *pBeginInfo) {
    if (Venus_Owns(commandBuffer)) return Venus_vkBeginCommandBuffer(commandBuffer, pBeginInfo);
    (void)pBeginInfo;
    VkResult r = vkResetCommandBuffer(commandBuffer, 0);                /* beginning resets implicitly */
    if (r == VK_SUCCESS) commandBuffer->recording = VK_TRUE;
    return r;
}

VkResult vkEndCommandBuffer(VkCommandBuffer commandBuffer) {
    if (Venus_Owns(commandBuffer)) return Venus_vkEndCommandBuffer(commandBuffer);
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
    if (Venus_Owns(commandBuffer)) { Venus_vkCmdClearColorImage(commandBuffer, image, imageLayout, pColor, rangeCount, pRanges); return; }
    (void)imageLayout; (void)rangeCount; (void)pRanges;            /* one mip, one layer: every range is the whole image */
    lzvk_cmd_t *c = lzvk_record(commandBuffer);
    if (!c || !pColor) return;
    c->op = LZVK_CLEAR;
    c->dst = image;
    c->color = *pColor;
}

void vkCmdCopyImage(VkCommandBuffer commandBuffer, VkImage srcImage, VkImageLayout srcImageLayout, VkImage dstImage,
                    VkImageLayout dstImageLayout, uint32_t regionCount, const VkImageCopy *pRegions) {
    if (Venus_Owns(commandBuffer)) { Venus_vkCmdCopyImage(commandBuffer, srcImage, srcImageLayout, dstImage, dstImageLayout, regionCount, pRegions); return; }
    (void)srcImageLayout; (void)dstImageLayout;
    for (uint32_t i = 0; pRegions && i < regionCount; i++) {
        lzvk_cmd_t *c = lzvk_record(commandBuffer);
        if (!c) return;
        c->op = LZVK_COPY; c->src = srcImage; c->dst = dstImage; c->copy = pRegions[i];
    }
}

void vkCmdBlitImage(VkCommandBuffer commandBuffer, VkImage srcImage, VkImageLayout srcImageLayout, VkImage dstImage,
                    VkImageLayout dstImageLayout, uint32_t regionCount, const VkImageBlit *pRegions, VkFilter filter) {
    if (Venus_Owns(commandBuffer)) { Venus_vkCmdBlitImage(commandBuffer, srcImage, srcImageLayout, dstImage, dstImageLayout, regionCount, pRegions, filter); return; }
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
    if (Venus_Owns(commandBuffer)) { Venus_vkCmdPipelineBarrier(commandBuffer, srcStageMask, dstStageMask, dependencyFlags, memoryBarrierCount, pMemoryBarriers, bufferMemoryBarrierCount, pBufferMemoryBarriers, imageMemoryBarrierCount, pImageMemoryBarriers); return; }
    /* Commands run one after another on one CPU and images are always linear: there is nothing to wait for or to convert. */
    (void)commandBuffer; (void)srcStageMask; (void)dstStageMask; (void)dependencyFlags; (void)memoryBarrierCount; (void)pMemoryBarriers;
    (void)bufferMemoryBarrierCount; (void)pBufferMemoryBarriers; (void)imageMemoryBarrierCount; (void)pImageMemoryBarriers;
}

/* ---- image views, render passes, framebuffers ----------------------------------------------------------------------------------
 * Enough of the render-pass model for clears: one colour attachment, one subpass. vkCmdClearAttachments is how Vulkan fills rectangles
 * of an attachment without a pipeline; drawing with pipelines and shaders is a later stage. */

VkResult vkCreateImageView(VkDevice device, const VkImageViewCreateInfo *pCreateInfo, const VkAllocationCallbacks *pAllocator, VkImageView *pView) {
    if (Venus_Owns(device)) return Venus_vkCreateImageView(device, pCreateInfo, pAllocator, pView);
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
    if (Venus_Owns(device)) { Venus_vkDestroyImageView(device, imageView, pAllocator); return; }
    (void)device; (void)pAllocator;
    lzvk_free(imageView);
}

VkResult vkCreateRenderPass(VkDevice device, const VkRenderPassCreateInfo *pCreateInfo, const VkAllocationCallbacks *pAllocator,
                            VkRenderPass *pRenderPass) {
    if (Venus_Owns(device)) return Venus_vkCreateRenderPass(device, pCreateInfo, pAllocator, pRenderPass);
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
    if (Venus_Owns(device)) { Venus_vkDestroyRenderPass(device, renderPass, pAllocator); return; }
    (void)device; (void)pAllocator;
    lzvk_free(renderPass);
}

VkResult vkCreateFramebuffer(VkDevice device, const VkFramebufferCreateInfo *pCreateInfo, const VkAllocationCallbacks *pAllocator,
                             VkFramebuffer *pFramebuffer) {
    if (Venus_Owns(device)) return Venus_vkCreateFramebuffer(device, pCreateInfo, pAllocator, pFramebuffer);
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
    if (Venus_Owns(device)) { Venus_vkDestroyFramebuffer(device, framebuffer, pAllocator); return; }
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
    if (Venus_Owns(commandBuffer)) { Venus_vkCmdBeginRenderPass(commandBuffer, pRenderPassBegin, contents); return; }
    (void)contents;
    if (!commandBuffer || commandBuffer->magic != LZVK_MAGIC || !pRenderPassBegin || !pRenderPassBegin->framebuffer) return;
    commandBuffer->fb = pRenderPassBegin->framebuffer;
    if (pRenderPassBegin->framebuffer->pass->load == VK_ATTACHMENT_LOAD_OP_CLEAR && pRenderPassBegin->clearValueCount >= 1)
        lzvk_record_clear_rect(commandBuffer, &pRenderPassBegin->renderArea, &pRenderPassBegin->pClearValues[0].color);
}

void vkCmdEndRenderPass(VkCommandBuffer commandBuffer) {
    if (Venus_Owns(commandBuffer)) { Venus_vkCmdEndRenderPass(commandBuffer); return; }
    if (commandBuffer && commandBuffer->magic == LZVK_MAGIC) commandBuffer->fb = VK_NULL_HANDLE;
}

void vkCmdClearAttachments(VkCommandBuffer commandBuffer, uint32_t attachmentCount, const VkClearAttachment *pAttachments,
                           uint32_t rectCount, const VkClearRect *pRects) {
    if (Venus_Owns(commandBuffer)) { Venus_vkCmdClearAttachments(commandBuffer, attachmentCount, pAttachments, rectCount, pRects); return; }
    if (!commandBuffer || commandBuffer->magic != LZVK_MAGIC || !commandBuffer->fb) return;
    for (uint32_t a = 0; pAttachments && a < attachmentCount; a++) {
        if (!(pAttachments[a].aspectMask & VK_IMAGE_ASPECT_COLOR_BIT) || pAttachments[a].colorAttachment != 0) continue;
        for (uint32_t r = 0; pRects && r < rectCount; r++) lzvk_record_clear_rect(commandBuffer, &pRects[r].rect, &pAttachments[a].clearValue.color);
    }
}

/* ---- shaders and pipelines ---------------------------------------------------------------------------------------------------------
 * Graphics pipelines for what QuickDraw draws: triangle lists made by the vertex shader (no vertex buffers yet), one colour
 * attachment, fixed-function blending or logic ops, dynamic or fixed viewport and scissor. Shaders run on the interpreter in
 * vk_spirv.c; a module it cannot run is refused here, at creation. */

VkResult vkCreateShaderModule(VkDevice device, const VkShaderModuleCreateInfo *pCreateInfo, const VkAllocationCallbacks *pAllocator,
                              VkShaderModule *pShaderModule) {
    if (Venus_Owns(device)) return Venus_vkCreateShaderModule(device, pCreateInfo, pAllocator, pShaderModule);
    (void)device; (void)pAllocator;
    if (!pCreateInfo || !pShaderModule || !pCreateInfo->pCode || pCreateInfo->codeSize < 20 || (pCreateInfo->codeSize & 3u))
        return VK_ERROR_INITIALIZATION_FAILED;
    char why[64];
    lzspv_module *probe = lzspv_load(pCreateInfo->pCode, pCreateInfo->codeSize / 4u, why, sizeof why);
    if (!probe) {
        char line[112];
        snprintf(line, sizeof line, "[VK] shader module refused: %s\n", why[0] ? why : "out of memory");
        serial_puts(line);
        return VK_ERROR_INITIALIZATION_FAILED;
    }
    lzspv_free(probe);
    struct VkShaderModule_T *sm = lzvk_alloc(sizeof *sm);
    if (!sm) return VK_ERROR_OUT_OF_HOST_MEMORY;
    sm->code = lzvk_alloc(pCreateInfo->codeSize);
    if (!sm->code) { lzvk_free(sm); return VK_ERROR_OUT_OF_HOST_MEMORY; }
    memcpy(sm->code, pCreateInfo->pCode, pCreateInfo->codeSize);
    sm->words = pCreateInfo->codeSize / 4u;
    *pShaderModule = sm;
    return VK_SUCCESS;
}

void vkDestroyShaderModule(VkDevice device, VkShaderModule shaderModule, const VkAllocationCallbacks *pAllocator) {
    if (Venus_Owns(device)) { Venus_vkDestroyShaderModule(device, shaderModule, pAllocator); return; }
    (void)device; (void)pAllocator;
    if (!shaderModule) return;
    lzvk_free(shaderModule->code);
    lzvk_free(shaderModule);
}

VkResult vkCreatePipelineLayout(VkDevice device, const VkPipelineLayoutCreateInfo *pCreateInfo, const VkAllocationCallbacks *pAllocator,
                                VkPipelineLayout *pPipelineLayout) {
    if (Venus_Owns(device)) return Venus_vkCreatePipelineLayout(device, pCreateInfo, pAllocator, pPipelineLayout);
    (void)device; (void)pAllocator;
    if (!pCreateInfo || !pPipelineLayout) return VK_ERROR_INITIALIZATION_FAILED;
    if (pCreateInfo->setLayoutCount > LZVK_MAX_SETS) return VK_ERROR_FEATURE_NOT_PRESENT;
    struct VkPipelineLayout_T *l = lzvk_alloc(sizeof *l);
    if (!l) return VK_ERROR_OUT_OF_HOST_MEMORY;
    l->set_count = pCreateInfo->setLayoutCount;
    for (uint32_t i = 0; i < pCreateInfo->pushConstantRangeCount; i++) {
        uint32_t end = pCreateInfo->pPushConstantRanges[i].offset + pCreateInfo->pPushConstantRanges[i].size;
        if (end > LZVK_PUSH_MAX) { lzvk_free(l); return VK_ERROR_INITIALIZATION_FAILED; }
        if (end > l->push_size) l->push_size = end;
    }
    *pPipelineLayout = l;
    return VK_SUCCESS;
}

/* ---- samplers and descriptors ------------------------------------------------------------------------------------------------------
 * Images reach shaders as combined image samplers (or sampled images), read with texelFetch. A set holds one image view per binding;
 * a draw takes the sets bound when it was recorded and reads their images when it runs, as Vulkan does. */

VkResult vkCreateSampler(VkDevice device, const VkSamplerCreateInfo *pCreateInfo, const VkAllocationCallbacks *pAllocator, VkSampler *pSampler) {
    if (Venus_Owns(device)) return Venus_vkCreateSampler(device, pCreateInfo, pAllocator, pSampler);
    (void)device; (void)pAllocator;
    if (!pCreateInfo || !pSampler) return VK_ERROR_INITIALIZATION_FAILED;
    struct VkSampler_T *sm = lzvk_alloc(sizeof *sm);
    if (!sm) return VK_ERROR_OUT_OF_HOST_MEMORY;
    sm->magic = LZVK_MAGIC;
    *pSampler = sm;
    return VK_SUCCESS;
}

void vkDestroySampler(VkDevice device, VkSampler sampler, const VkAllocationCallbacks *pAllocator) {
    if (Venus_Owns(device)) { Venus_vkDestroySampler(device, sampler, pAllocator); return; }
    (void)device; (void)pAllocator;
    lzvk_free(sampler);
}

VkResult vkCreateDescriptorSetLayout(VkDevice device, const VkDescriptorSetLayoutCreateInfo *pCreateInfo, const VkAllocationCallbacks *pAllocator,
                                     VkDescriptorSetLayout *pSetLayout) {
    if (Venus_Owns(device)) return Venus_vkCreateDescriptorSetLayout(device, pCreateInfo, pAllocator, pSetLayout);
    (void)device; (void)pAllocator;
    if (!pCreateInfo || !pSetLayout || pCreateInfo->bindingCount > LZVK_MAX_BINDINGS) return VK_ERROR_INITIALIZATION_FAILED;
    struct VkDescriptorSetLayout_T *l = lzvk_alloc(sizeof *l);
    if (!l) return VK_ERROR_OUT_OF_HOST_MEMORY;
    for (uint32_t i = 0; i < pCreateInfo->bindingCount; i++) {
        const VkDescriptorSetLayoutBinding *b = &pCreateInfo->pBindings[i];
        if ((b->descriptorType != VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER && b->descriptorType != VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE) ||
            b->descriptorCount != 1) { lzvk_free(l); return VK_ERROR_FEATURE_NOT_PRESENT; }   /* buffers, arrays: deferred */
        l->binding[l->count++] = b->binding;
    }
    *pSetLayout = l;
    return VK_SUCCESS;
}

void vkDestroyDescriptorSetLayout(VkDevice device, VkDescriptorSetLayout descriptorSetLayout, const VkAllocationCallbacks *pAllocator) {
    if (Venus_Owns(device)) { Venus_vkDestroyDescriptorSetLayout(device, descriptorSetLayout, pAllocator); return; }
    (void)device; (void)pAllocator;
    lzvk_free(descriptorSetLayout);
}

VkResult vkCreateDescriptorPool(VkDevice device, const VkDescriptorPoolCreateInfo *pCreateInfo, const VkAllocationCallbacks *pAllocator,
                                VkDescriptorPool *pDescriptorPool) {
    if (Venus_Owns(device)) return Venus_vkCreateDescriptorPool(device, pCreateInfo, pAllocator, pDescriptorPool);
    (void)device; (void)pAllocator;
    if (!pCreateInfo || !pDescriptorPool) return VK_ERROR_INITIALIZATION_FAILED;
    struct VkDescriptorPool_T *pool = lzvk_alloc(sizeof *pool);
    if (!pool) return VK_ERROR_OUT_OF_HOST_MEMORY;
    pool->max_sets = pCreateInfo->maxSets;
    pool->free_ok = (pCreateInfo->flags & VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT) != 0;
    *pDescriptorPool = pool;
    return VK_SUCCESS;
}

VkResult vkResetDescriptorPool(VkDevice device, VkDescriptorPool descriptorPool, VkDescriptorPoolResetFlags flags) {
    if (Venus_Owns(device)) return Venus_vkResetDescriptorPool(device, descriptorPool, flags);
    (void)device; (void)flags;
    if (!descriptorPool) return VK_SUCCESS;
    while (descriptorPool->sets) { struct VkDescriptorSet_T *n = descriptorPool->sets->next; lzvk_free(descriptorPool->sets); descriptorPool->sets = n; }
    descriptorPool->used = 0;
    return VK_SUCCESS;
}

void vkDestroyDescriptorPool(VkDevice device, VkDescriptorPool descriptorPool, const VkAllocationCallbacks *pAllocator) {
    if (Venus_Owns(device)) { Venus_vkDestroyDescriptorPool(device, descriptorPool, pAllocator); return; }
    (void)pAllocator;
    vkResetDescriptorPool(device, descriptorPool, 0);
    lzvk_free(descriptorPool);
}

VkResult vkAllocateDescriptorSets(VkDevice device, const VkDescriptorSetAllocateInfo *pAllocateInfo, VkDescriptorSet *pDescriptorSets) {
    if (Venus_Owns(device)) return Venus_vkAllocateDescriptorSets(device, pAllocateInfo, pDescriptorSets);
    (void)device;
    if (!pAllocateInfo || !pDescriptorSets || !pAllocateInfo->descriptorPool) return VK_ERROR_INITIALIZATION_FAILED;
    VkDescriptorPool pool = pAllocateInfo->descriptorPool;
    for (uint32_t i = 0; i < pAllocateInfo->descriptorSetCount; i++) pDescriptorSets[i] = VK_NULL_HANDLE;
    if (pool->used + pAllocateInfo->descriptorSetCount > pool->max_sets) return VK_ERROR_OUT_OF_POOL_MEMORY;
    for (uint32_t i = 0; i < pAllocateInfo->descriptorSetCount; i++) {
        struct VkDescriptorSet_T *set = lzvk_alloc(sizeof *set);
        if (!set) {
            if (pool->free_ok && i) vkFreeDescriptorSets(device, pool, i, pDescriptorSets);
            return VK_ERROR_OUT_OF_HOST_MEMORY;
        }
        set->layout = pAllocateInfo->pSetLayouts[i];
        set->next = pool->sets;
        pool->sets = set;
        pool->used++;
        pDescriptorSets[i] = set;
    }
    return VK_SUCCESS;
}

VkResult vkFreeDescriptorSets(VkDevice device, VkDescriptorPool descriptorPool, uint32_t descriptorSetCount, const VkDescriptorSet *pDescriptorSets) {
    if (Venus_Owns(device)) return Venus_vkFreeDescriptorSets(device, descriptorPool, descriptorSetCount, pDescriptorSets);
    (void)device;
    if (!descriptorPool || !descriptorPool->free_ok) return VK_ERROR_INITIALIZATION_FAILED;   /* only a pool made to free sets can */
    for (uint32_t i = 0; pDescriptorSets && i < descriptorSetCount; i++) {
        for (struct VkDescriptorSet_T **pp = &descriptorPool->sets; *pp; pp = &(*pp)->next) {
            if (*pp != pDescriptorSets[i]) continue;
            struct VkDescriptorSet_T *dead = *pp;
            *pp = dead->next;
            lzvk_free(dead);
            descriptorPool->used--;
            break;
        }
    }
    return VK_SUCCESS;
}

static int lzvk_set_slot(VkDescriptorSet set, uint32_t binding) {
    for (uint32_t i = 0; set && set->layout && i < set->layout->count; i++) if (set->layout->binding[i] == binding) return (int)i;
    return -1;
}

void vkUpdateDescriptorSets(VkDevice device, uint32_t descriptorWriteCount, const VkWriteDescriptorSet *pDescriptorWrites,
                            uint32_t descriptorCopyCount, const VkCopyDescriptorSet *pDescriptorCopies) {
    if (Venus_Owns(device)) { Venus_vkUpdateDescriptorSets(device, descriptorWriteCount, pDescriptorWrites, descriptorCopyCount, pDescriptorCopies); return; }
    (void)device;
    for (uint32_t i = 0; pDescriptorWrites && i < descriptorWriteCount; i++) {
        const VkWriteDescriptorSet *wr = &pDescriptorWrites[i];
        if (wr->descriptorType != VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER && wr->descriptorType != VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE) continue;
        for (uint32_t k = 0; wr->pImageInfo && k < wr->descriptorCount; k++) {
            int slot = lzvk_set_slot(wr->dstSet, wr->dstBinding + wr->dstArrayElement + k);
            if (slot >= 0) wr->dstSet->view[slot] = wr->pImageInfo[k].imageView;
        }
    }
    for (uint32_t i = 0; pDescriptorCopies && i < descriptorCopyCount; i++) {
        const VkCopyDescriptorSet *cp = &pDescriptorCopies[i];
        for (uint32_t k = 0; k < cp->descriptorCount; k++) {
            int from = lzvk_set_slot(cp->srcSet, cp->srcBinding + cp->srcArrayElement + k);
            int to = lzvk_set_slot(cp->dstSet, cp->dstBinding + cp->dstArrayElement + k);
            if (from >= 0 && to >= 0) cp->dstSet->view[to] = cp->srcSet->view[from];
        }
    }
}

void vkCmdBindDescriptorSets(VkCommandBuffer commandBuffer, VkPipelineBindPoint pipelineBindPoint, VkPipelineLayout layout, uint32_t firstSet,
                             uint32_t descriptorSetCount, const VkDescriptorSet *pDescriptorSets, uint32_t dynamicOffsetCount,
                             const uint32_t *pDynamicOffsets) {
    if (Venus_Owns(commandBuffer)) { Venus_vkCmdBindDescriptorSets(commandBuffer, pipelineBindPoint, layout, firstSet, descriptorSetCount, pDescriptorSets, dynamicOffsetCount, pDynamicOffsets); return; }
    (void)layout; (void)dynamicOffsetCount; (void)pDynamicOffsets;     /* no dynamic buffers: no offsets to apply */
    if (!commandBuffer || commandBuffer->magic != LZVK_MAGIC || pipelineBindPoint != VK_PIPELINE_BIND_POINT_GRAPHICS || !pDescriptorSets) return;
    for (uint32_t i = 0; i < descriptorSetCount && firstSet + i < LZVK_MAX_SETS; i++) commandBuffer->sets[firstSet + i] = pDescriptorSets[i];
}

void vkDestroyPipelineLayout(VkDevice device, VkPipelineLayout pipelineLayout, const VkAllocationCallbacks *pAllocator) {
    if (Venus_Owns(device)) { Venus_vkDestroyPipelineLayout(device, pipelineLayout, pAllocator); return; }
    (void)device; (void)pAllocator;
    lzvk_free(pipelineLayout);
}

void vkDestroyPipeline(VkDevice device, VkPipeline pipeline, const VkAllocationCallbacks *pAllocator) {
    if (Venus_Owns(device)) { Venus_vkDestroyPipeline(device, pipeline, pAllocator); return; }
    (void)device; (void)pAllocator;
    if (!pipeline) return;
    lzspv_free(pipeline->vs);
    lzspv_free(pipeline->fs);
    lzvk_free(pipeline);
}

static VkResult lzvk_make_pipeline(const VkGraphicsPipelineCreateInfo *ci, VkPipeline *out) {
    if (!ci->pRasterizationState || !ci->pColorBlendState || !ci->renderPass) return VK_ERROR_INITIALIZATION_FAILED;
    if (ci->pVertexInputState && (ci->pVertexInputState->vertexBindingDescriptionCount || ci->pVertexInputState->vertexAttributeDescriptionCount))
        return VK_ERROR_FEATURE_NOT_PRESENT;                            /* vertex buffers: deferred */
    if (ci->pInputAssemblyState && ci->pInputAssemblyState->topology != VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST) return VK_ERROR_FEATURE_NOT_PRESENT;
    if (ci->pRasterizationState->polygonMode != VK_POLYGON_MODE_FILL || ci->pRasterizationState->rasterizerDiscardEnable ||
        ci->pRasterizationState->cullMode != VK_CULL_MODE_NONE) return VK_ERROR_FEATURE_NOT_PRESENT;
    const VkPipelineColorBlendStateCreateInfo *cb = ci->pColorBlendState;
    if (cb->attachmentCount != 1) return VK_ERROR_FEATURE_NOT_PRESENT;
    const VkPipelineColorBlendAttachmentState *ba = &cb->pAttachments[0];
    if (ba->blendEnable && (ba->srcColorBlendFactor > VK_BLEND_FACTOR_SRC_ALPHA_SATURATE || ba->dstColorBlendFactor > VK_BLEND_FACTOR_SRC_ALPHA_SATURATE ||
        ba->srcAlphaBlendFactor > VK_BLEND_FACTOR_SRC_ALPHA_SATURATE || ba->dstAlphaBlendFactor > VK_BLEND_FACTOR_SRC_ALPHA_SATURATE ||
        ba->colorBlendOp > VK_BLEND_OP_MAX || ba->alphaBlendOp > VK_BLEND_OP_MAX))
        return VK_ERROR_FEATURE_NOT_PRESENT;                            /* dual-source and advanced blending: not offered */
    struct VkPipeline_T *p = lzvk_alloc(sizeof *p);
    if (!p) return VK_ERROR_OUT_OF_HOST_MEMORY;
    p->logic = cb->logicOpEnable;
    p->op = cb->logicOp;
    p->write_mask = ba->colorWriteMask;
    p->set_count = ci->layout ? ci->layout->set_count : 0;
    p->blend = *ba;
    memcpy(p->blend_constants, cb->blendConstants, sizeof p->blend_constants);
    if (ci->pViewportState && ci->pViewportState->pViewports) p->viewport = ci->pViewportState->pViewports[0];
    if (ci->pViewportState && ci->pViewportState->pScissors) p->scissor = ci->pViewportState->pScissors[0];
    for (uint32_t i = 0; ci->pDynamicState && i < ci->pDynamicState->dynamicStateCount; i++) {
        if (ci->pDynamicState->pDynamicStates[i] == VK_DYNAMIC_STATE_VIEWPORT) p->dyn_viewport = VK_TRUE;
        else if (ci->pDynamicState->pDynamicStates[i] == VK_DYNAMIC_STATE_SCISSOR) p->dyn_scissor = VK_TRUE;
    }
    for (uint32_t i = 0; i < ci->stageCount; i++) {
        const VkPipelineShaderStageCreateInfo *st = &ci->pStages[i];
        if (!st->module || !st->pName) continue;
        lzspv_module *m = lzspv_load(st->module->code, st->module->words, NULL, 0);
        if (!m) break;
        if (st->stage == VK_SHADER_STAGE_VERTEX_BIT && !p->vs && lzspv_has_entry(m, st->pName, 0)) {
            p->vs = m; strncpy(p->vs_entry, st->pName, sizeof p->vs_entry - 1);
        } else if (st->stage == VK_SHADER_STAGE_FRAGMENT_BIT && !p->fs && lzspv_has_entry(m, st->pName, 4)) {
            p->fs = m; strncpy(p->fs_entry, st->pName, sizeof p->fs_entry - 1);
        } else lzspv_free(m);
    }
    if (!p->vs || !p->fs) { vkDestroyPipeline(VK_NULL_HANDLE, p, NULL); return VK_ERROR_INITIALIZATION_FAILED; }
    *out = p;
    return VK_SUCCESS;
}

VkResult vkCreateGraphicsPipelines(VkDevice device, VkPipelineCache pipelineCache, uint32_t createInfoCount,
                                   const VkGraphicsPipelineCreateInfo *pCreateInfos, const VkAllocationCallbacks *pAllocator, VkPipeline *pPipelines) {
    if (Venus_Owns(device)) return Venus_vkCreateGraphicsPipelines(device, pipelineCache, createInfoCount, pCreateInfos, pAllocator, pPipelines);
    (void)device; (void)pipelineCache; (void)pAllocator;
    VkResult res = VK_SUCCESS;
    for (uint32_t i = 0; i < createInfoCount; i++) {
        pPipelines[i] = VK_NULL_HANDLE;
        VkResult r = lzvk_make_pipeline(&pCreateInfos[i], &pPipelines[i]);
        if (r != VK_SUCCESS) res = r;
    }
    return res;
}

void vkCmdBindPipeline(VkCommandBuffer commandBuffer, VkPipelineBindPoint pipelineBindPoint, VkPipeline pipeline) {
    if (Venus_Owns(commandBuffer)) { Venus_vkCmdBindPipeline(commandBuffer, pipelineBindPoint, pipeline); return; }
    if (commandBuffer && commandBuffer->magic == LZVK_MAGIC && pipelineBindPoint == VK_PIPELINE_BIND_POINT_GRAPHICS) commandBuffer->pipeline = pipeline;
}

void vkCmdPushConstants(VkCommandBuffer commandBuffer, VkPipelineLayout layout, VkShaderStageFlags stageFlags, uint32_t offset, uint32_t size,
                        const void *pValues) {
    if (Venus_Owns(commandBuffer)) { Venus_vkCmdPushConstants(commandBuffer, layout, stageFlags, offset, size, pValues); return; }
    (void)layout; (void)stageFlags;
    if (!commandBuffer || commandBuffer->magic != LZVK_MAGIC || !pValues || offset + size > LZVK_PUSH_MAX) return;
    memcpy(commandBuffer->push + offset, pValues, size);
}

void vkCmdSetViewport(VkCommandBuffer commandBuffer, uint32_t firstViewport, uint32_t viewportCount, const VkViewport *pViewports) {
    if (Venus_Owns(commandBuffer)) { Venus_vkCmdSetViewport(commandBuffer, firstViewport, viewportCount, pViewports); return; }
    if (commandBuffer && commandBuffer->magic == LZVK_MAGIC && firstViewport == 0 && viewportCount >= 1 && pViewports) commandBuffer->viewport = pViewports[0];
}

void vkCmdSetScissor(VkCommandBuffer commandBuffer, uint32_t firstScissor, uint32_t scissorCount, const VkRect2D *pScissors) {
    if (Venus_Owns(commandBuffer)) { Venus_vkCmdSetScissor(commandBuffer, firstScissor, scissorCount, pScissors); return; }
    if (commandBuffer && commandBuffer->magic == LZVK_MAGIC && firstScissor == 0 && scissorCount >= 1 && pScissors) commandBuffer->scissor = pScissors[0];
}

void vkCmdDraw(VkCommandBuffer commandBuffer, uint32_t vertexCount, uint32_t instanceCount, uint32_t firstVertex, uint32_t firstInstance) {
    if (Venus_Owns(commandBuffer)) { Venus_vkCmdDraw(commandBuffer, vertexCount, instanceCount, firstVertex, firstInstance); return; }
    if (!commandBuffer || commandBuffer->magic != LZVK_MAGIC || !commandBuffer->fb || !commandBuffer->pipeline) return;
    struct lzvk_draw *d = lzvk_alloc(sizeof *d);
    if (!d) { commandBuffer->failed = VK_TRUE; return; }
    lzvk_cmd_t *c = lzvk_record(commandBuffer);
    if (!c) { lzvk_free(d); return; }
    c->op = LZVK_DRAW;
    c->draw = d;
    d->pipeline = commandBuffer->pipeline;
    d->fb = commandBuffer->fb;
    d->viewport = commandBuffer->pipeline->dyn_viewport ? commandBuffer->viewport : commandBuffer->pipeline->viewport;
    d->scissor = commandBuffer->pipeline->dyn_scissor ? commandBuffer->scissor : commandBuffer->pipeline->scissor;
    d->vertex_count = vertexCount; d->instance_count = instanceCount; d->first_vertex = firstVertex; d->first_instance = firstInstance;
    memcpy(d->push, commandBuffer->push, LZVK_PUSH_MAX);
    /* only the sets the pipeline's layout declares: one bound for an earlier pipeline (and perhaps freed since) is not this draw's */
    for (uint32_t s = 0; s < commandBuffer->pipeline->set_count && s < LZVK_MAX_SETS; s++) d->sets[s] = commandBuffer->sets[s];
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

static uint8_t lzvk_logic(VkLogicOp op, uint8_t s, uint8_t d) {
    switch (op) {
        case VK_LOGIC_OP_CLEAR:         return 0;
        case VK_LOGIC_OP_AND:           return (uint8_t)(s & d);
        case VK_LOGIC_OP_AND_REVERSE:   return (uint8_t)(s & ~d);
        case VK_LOGIC_OP_COPY:          return s;
        case VK_LOGIC_OP_AND_INVERTED:  return (uint8_t)(~s & d);
        case VK_LOGIC_OP_NO_OP:         return d;
        case VK_LOGIC_OP_XOR:           return (uint8_t)(s ^ d);
        case VK_LOGIC_OP_OR:            return (uint8_t)(s | d);
        case VK_LOGIC_OP_NOR:           return (uint8_t)~(s | d);
        case VK_LOGIC_OP_EQUIVALENT:    return (uint8_t)~(s ^ d);
        case VK_LOGIC_OP_INVERT:        return (uint8_t)~d;
        case VK_LOGIC_OP_OR_REVERSE:    return (uint8_t)(s | ~d);
        case VK_LOGIC_OP_COPY_INVERTED: return (uint8_t)~s;
        case VK_LOGIC_OP_OR_INVERTED:   return (uint8_t)(~s | d);
        case VK_LOGIC_OP_NAND:          return (uint8_t)~(s & d);
        case VK_LOGIC_OP_SET:           return 0xFF;
        default:                        return s;
    }
}

/* One factor of the blend equation for component c (0-3, RGBA) */
static float lzvk_factor(VkBlendFactor f, const float s[4], const float d[4], const float k[4], int c) {
    switch (f) {
        case VK_BLEND_FACTOR_ZERO:                     return 0.0f;
        case VK_BLEND_FACTOR_ONE:                      return 1.0f;
        case VK_BLEND_FACTOR_SRC_COLOR:                return s[c];
        case VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR:      return 1.0f - s[c];
        case VK_BLEND_FACTOR_DST_COLOR:                return d[c];
        case VK_BLEND_FACTOR_ONE_MINUS_DST_COLOR:      return 1.0f - d[c];
        case VK_BLEND_FACTOR_SRC_ALPHA:                return s[3];
        case VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA:      return 1.0f - s[3];
        case VK_BLEND_FACTOR_DST_ALPHA:                return d[3];
        case VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA:      return 1.0f - d[3];
        case VK_BLEND_FACTOR_CONSTANT_COLOR:           return k[c];
        case VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_COLOR: return 1.0f - k[c];
        case VK_BLEND_FACTOR_CONSTANT_ALPHA:           return k[3];
        case VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_ALPHA: return 1.0f - k[3];
        case VK_BLEND_FACTOR_SRC_ALPHA_SATURATE:       return c == 3 ? 1.0f : (s[3] < 1.0f - d[3] ? s[3] : 1.0f - d[3]);
        default:                                       return 0.0f;
    }
}

/* The blended RGBA of source s (the shader's output, clamped as a UNORM attachment does) over destination d. */
static void lzvk_blend(const VkPipelineColorBlendAttachmentState *b, const float k[4], const float src[4], const float d[4], uint8_t out[4]) {
    float s[4];
    for (int c = 0; c < 4; c++) s[c] = src[c] < 0.0f ? 0.0f : (src[c] > 1.0f ? 1.0f : src[c]);
    for (int c = 0; c < 4; c++) {
        VkBlendOp op = c < 3 ? b->colorBlendOp : b->alphaBlendOp;
        float sf = lzvk_factor(c < 3 ? b->srcColorBlendFactor : b->srcAlphaBlendFactor, s, d, k, c);
        float df = lzvk_factor(c < 3 ? b->dstColorBlendFactor : b->dstAlphaBlendFactor, s, d, k, c);
        float r;
        switch (op) {
            case VK_BLEND_OP_SUBTRACT:         r = s[c] * sf - d[c] * df; break;
            case VK_BLEND_OP_REVERSE_SUBTRACT: r = d[c] * df - s[c] * sf; break;
            case VK_BLEND_OP_MIN:              r = s[c] < d[c] ? s[c] : d[c]; break;
            case VK_BLEND_OP_MAX:              r = s[c] > d[c] ? s[c] : d[c]; break;
            default:                           r = s[c] * sf + d[c] * df; break;
        }
        out[c] = lzvk_unorm8(r);
    }
}

/* Edge function in 1/256-pixel units: positive on the inside of a counter-clockwise (in this y-down space: positive-area) triangle. */
static int64_t lzvk_edge(int64_t ax, int64_t ay, int64_t bx, int64_t by, int64_t px, int64_t py) {
    return (bx - ax) * (py - ay) - (by - ay) * (px - ax);
}

/* The top-left rule, for an edge of a positive-area triangle: a pixel centre exactly on an edge belongs to the triangle only for a
 * top edge (horizontal, inside below) or a left edge (inside to its right), so an edge two triangles share is drawn once. */
static bool lzvk_top_left(int64_t ax, int64_t ay, int64_t bx, int64_t by) {
    int64_t dx = bx - ax, dy = by - ay;
    return (dy == 0 && dx > 0) || dy < 0;
}

static void lzvk_exec_draw(const lzvk_cmd_t *c) {
    const struct lzvk_draw *d = c->draw;
    VkPipeline p = d ? d->pipeline : VK_NULL_HANDLE;
    if (!p || !d->fb || !d->fb->view) return;
    VkImage img = d->fb->view->image;
    if (!img || !img->pixels) return;
    int32_t cx0 = d->scissor.offset.x, cy0 = d->scissor.offset.y;
    int32_t cx1 = cx0 + (int32_t)d->scissor.extent.width, cy1 = cy0 + (int32_t)d->scissor.extent.height;
    if (cx0 < 0) cx0 = 0;
    if (cy0 < 0) cy0 = 0;
    if (cx1 > (int32_t)d->fb->width) cx1 = (int32_t)d->fb->width;
    if (cy1 > (int32_t)d->fb->height) cy1 = (int32_t)d->fb->height;
    static const uint8_t chan_bgra[4] = { 4, 2, 1, 8 }, chan_rgba[4] = { 1, 2, 4, 8 };   /* write-mask bit of each byte */
    const uint8_t *chan = img->format == VK_FORMAT_B8G8R8A8_UNORM ? chan_bgra : chan_rgba;
    lzspv_io io;
    memset(&io, 0, sizeof io);
    io.push = d->push;
    io.push_size = LZVK_PUSH_MAX;
    lzspv_image images[LZVK_MAX_SETS * LZVK_MAX_BINDINGS];
    uint32_t nimages = 0;
    for (uint32_t s = 0; s < LZVK_MAX_SETS; s++) {
        VkDescriptorSet set = d->sets[s];
        for (uint32_t i = 0; set && set->layout && i < set->layout->count; i++) {
            VkImage im = set->view[i] ? set->view[i]->image : VK_NULL_HANDLE;
            if (!im || !im->pixels) continue;
            images[nimages++] = (lzspv_image){ s, set->layout->binding[i], im->pixels, im->width, im->height, (size_t)im->row_pitch,
                                               im->format == VK_FORMAT_B8G8R8A8_UNORM };
        }
    }
    io.images = images;
    io.image_count = nimages;
    for (uint32_t inst = 0; inst < d->instance_count; inst++) {
        io.instance_index = (int32_t)(d->first_instance + inst);
        for (uint32_t v = 0; v + 2 < d->vertex_count; v += 3) {
            int64_t X[3], Y[3];
            bool ok = true;
            for (int k = 0; k < 3 && ok; k++) {
                io.vertex_index = (int32_t)(d->first_vertex + v + (uint32_t)k);
                if (!lzspv_run(p->vs, p->vs_entry, 0, &io) || io.position[3] <= 0.0f) { ok = false; break; }
                float xn = io.position[0] / io.position[3], yn = io.position[1] / io.position[3];
                float xw = d->viewport.x + (xn + 1.0f) * d->viewport.width * 0.5f, yw = d->viewport.y + (yn + 1.0f) * d->viewport.height * 0.5f;
                X[k] = (int64_t)(xw * 256.0f + (xw >= 0 ? 0.5f : -0.5f));   /* snapped to 1/256 pixel */
                Y[k] = (int64_t)(yw * 256.0f + (yw >= 0 ? 0.5f : -0.5f));
            }
            if (!ok) continue;
            int64_t area = lzvk_edge(X[0], Y[0], X[1], Y[1], X[2], Y[2]);
            if (area == 0) continue;
            if (area < 0) { int64_t t = X[1]; X[1] = X[2]; X[2] = t; t = Y[1]; Y[1] = Y[2]; Y[2] = t; }
            int64_t minx = X[0], maxx = X[0], miny = Y[0], maxy = Y[0];
            for (int k = 1; k < 3; k++) {
                if (X[k] < minx) minx = X[k];
                if (X[k] > maxx) maxx = X[k];
                if (Y[k] < miny) miny = Y[k];
                if (Y[k] > maxy) maxy = Y[k];
            }
            int32_t px0 = (int32_t)(minx >> 8), px1 = (int32_t)((maxx + 255) >> 8), py0 = (int32_t)(miny >> 8), py1 = (int32_t)((maxy + 255) >> 8);
            if (px0 < cx0) px0 = cx0;
            if (py0 < cy0) py0 = cy0;
            if (px1 > cx1) px1 = cx1;
            if (py1 > cy1) py1 = cy1;
            bool tl0 = lzvk_top_left(X[1], Y[1], X[2], Y[2]), tl1 = lzvk_top_left(X[2], Y[2], X[0], Y[0]), tl2 = lzvk_top_left(X[0], Y[0], X[1], Y[1]);
            for (int32_t y = py0; y < py1; y++) {
                for (int32_t x = px0; x < px1; x++) {
                    int64_t sx = (int64_t)x * 256 + 128, sy = (int64_t)y * 256 + 128;
                    int64_t w0 = lzvk_edge(X[1], Y[1], X[2], Y[2], sx, sy), w1 = lzvk_edge(X[2], Y[2], X[0], Y[0], sx, sy), w2 = lzvk_edge(X[0], Y[0], X[1], Y[1], sx, sy);
                    if (w0 < 0 || w1 < 0 || w2 < 0) continue;
                    if ((w0 == 0 && !tl0) || (w1 == 0 && !tl1) || (w2 == 0 && !tl2)) continue;
                    io.frag_coord[0] = (float)x + 0.5f; io.frag_coord[1] = (float)y + 0.5f; io.frag_coord[2] = 0.0f; io.frag_coord[3] = 1.0f;
                    if (!lzspv_run(p->fs, p->fs_entry, 4, &io) || io.discarded) continue;
                    uint8_t *dst = img->pixels + (VkDeviceSize)y * img->row_pitch + (VkDeviceSize)x * img->bpp;
                    uint8_t rgba[4] = { lzvk_unorm8(io.color[0]), lzvk_unorm8(io.color[1]), lzvk_unorm8(io.color[2]), lzvk_unorm8(io.color[3]) }, src[4];
                    if (p->blend.blendEnable && !p->logic) {           /* logic ops, when enabled, replace blending */
                        uint8_t drgba[4];
                        lzvk_unpack(img->format, dst, drgba);
                        float df[4] = { (float)drgba[0] / 255.0f, (float)drgba[1] / 255.0f, (float)drgba[2] / 255.0f, (float)drgba[3] / 255.0f };
                        lzvk_blend(&p->blend, p->blend_constants, io.color, df, rgba);
                    }
                    lzvk_pack(img->format, rgba, src);
                    for (int k = 0; k < 4; k++) {
                        if (!(p->write_mask & chan[k])) continue;
                        dst[k] = p->logic ? lzvk_logic(p->op, src[k], dst[k]) : src[k];
                    }
                }
            }
        }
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
    if (Venus_Owns(queue)) return Venus_vkQueueSubmit(queue, submitCount, pSubmits, fence);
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
                    case LZVK_DRAW: lzvk_exec_draw(c); break;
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
    if (Venus_Owns(device)) return Venus_vkCreateFence(device, pCreateInfo, pAllocator, pFence);
    (void)device; (void)pAllocator;
    if (!pCreateInfo || !pFence) return VK_ERROR_INITIALIZATION_FAILED;
    struct VkFence_T *f = lzvk_alloc(sizeof *f);
    if (!f) return VK_ERROR_OUT_OF_HOST_MEMORY;
    f->signaled = (pCreateInfo->flags & VK_FENCE_CREATE_SIGNALED_BIT) ? VK_TRUE : VK_FALSE;
    *pFence = f;
    return VK_SUCCESS;
}

void vkDestroyFence(VkDevice device, VkFence fence, const VkAllocationCallbacks *pAllocator) {
    if (Venus_Owns(device)) { Venus_vkDestroyFence(device, fence, pAllocator); return; }
    (void)device; (void)pAllocator;
    lzvk_free(fence);
}

VkResult vkGetFenceStatus(VkDevice device, VkFence fence) {
    if (Venus_Owns(device)) return Venus_vkGetFenceStatus(device, fence);
    (void)device;
    return (fence && fence->signaled) ? VK_SUCCESS : VK_NOT_READY;
}

VkResult vkResetFences(VkDevice device, uint32_t fenceCount, const VkFence *pFences) {
    if (Venus_Owns(device)) return Venus_vkResetFences(device, fenceCount, pFences);
    (void)device;
    for (uint32_t i = 0; pFences && i < fenceCount; i++) if (pFences[i]) pFences[i]->signaled = VK_FALSE;
    return VK_SUCCESS;
}

VkResult vkWaitForFences(VkDevice device, uint32_t fenceCount, const VkFence *pFences, VkBool32 waitAll, uint64_t timeout) {
    if (Venus_Owns(device)) return Venus_vkWaitForFences(device, fenceCount, pFences, waitAll, timeout);
    (void)device; (void)timeout;                                        /* nothing is ever in flight: waiting cannot change the answer */
    uint32_t done = 0;
    for (uint32_t i = 0; pFences && i < fenceCount; i++) if (pFences[i] && pFences[i]->signaled) done++;
    if (waitAll ? done == fenceCount : done > 0) return VK_SUCCESS;
    return VK_TIMEOUT;
}

/*
 * QDVulkan.c - QuickDraw's pixels on Vulkan (see include/QuickDraw/QDVulkan.h)
 *
 * One Vulkan device, queue, command buffer and fence serve all of QuickDraw, made the first time a 32-bit GWorld is created. A copy is
 * recorded, submitted and waited for at once: CopyBits returns with the pixels in place, as QuickDraw callers expect.
 */
#include "QuickDraw/QDVulkan.h"
#include "vulkan/vk_lazarus.h"
#include "QuickDraw/QDBrush.h"
#include "QuickDraw/ColorQuickDraw.h"
#include "QuickDraw/GWorld.h"
#include "QuickDraw/QDRegions.h"
#include "QuickDrawConstants.h"
#include "gen/qd_brush_spv.h"
#include "System71StdLib.h"
#include "main.h"
#include <stdio.h>
#include <string.h>

#define QDVK_MAX_IMAGES 128

typedef struct {
    uint8_t *base;
    VkDeviceSize size, pitch;
    uint32_t width, height;
    VkImage img;
    VkDeviceMemory mem;
    VkImageView view;           /* made the first time the image is drawn into through a render pass, or read as a layer */
    VkFramebuffer fb;
    VkDescriptorSet set;        /* made the first time the image is composited as a layer */
} qdvk_image_t;

static int g_state;                 /* 0 not tried yet, 1 ready, -1 unavailable */
static bool g_cpu_only;             /* QDVK_SelfTest's CPU half: every entry point declines */
static uint32_t g_vk_ops;           /* operations done on Vulkan (QDVK_SelfTest checks its Vulkan half really used it) */
static VkInstance g_inst;
static VkDevice g_dev;
static VkQueue g_queue;
static VkCommandPool g_pool;
static VkCommandBuffer g_cb;
static VkFence g_fence;
static VkRenderPass g_pass;     /* one colour attachment, contents kept (load/store) */
static VkPipelineLayout g_layout;
static VkShaderModule g_vs, g_fs;
static VkPipeline g_brush[QDVK_OP_COUNT];      /* made on first use */
static bool g_brushes;                          /* the shaders loaded: brushes available */
static VkShaderModule g_cvs, g_cfs;             /* the compositor's layer shaders */
static VkSampler g_sampler;
static VkDescriptorSetLayout g_dsl;             /* one combined image sampler: the layer */
static VkDescriptorPool g_dpool;
static VkPipelineLayout g_clayout;
static VkPipeline g_over;                       /* source-over, premultiplied; made on first use */
static bool g_layers;                           /* the compositor's pipeline objects exist: translucent layers available */
static qdvk_image_t g_img[QDVK_MAX_IMAGES];
static qdvk_image_t g_screen;
static qdvk_image_t g_tile;          /* the 8x8 pattern tile, written by the host before each patterned fill */

static void qdvk_log(const char *s) { serial_puts(s); }    /* serial_printf drops [VK] */

static bool qdvk_has_ext(VkPhysicalDevice pd, const char *name) {
    VkExtensionProperties e[8];
    uint32_t n = 8;
    if (vkEnumerateDeviceExtensionProperties(pd, NULL, &n, e) < 0) return false;
    for (uint32_t i = 0; i < n; i++) if (strcmp(e[i].extensionName, name) == 0) return true;
    return false;
}

static bool qdvk_ready(void) {
    if (g_state) return g_state > 0;
    g_state = -1;
    VkApplicationInfo app = { .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO, .pApplicationName = "QuickDraw", .apiVersion = VK_API_VERSION_1_0 };
    VkInstanceCreateInfo ici = { .sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, .pApplicationInfo = &app };
    if (vkCreateInstance(&ici, NULL, &g_inst) != VK_SUCCESS) return false;
    VkPhysicalDevice pd = VK_NULL_HANDLE;
    uint32_t n = 1;
    if (vkEnumeratePhysicalDevices(g_inst, &n, &pd) < 0 || n < 1) return false;
    if (!qdvk_has_ext(pd, VK_KHR_EXTERNAL_MEMORY_EXTENSION_NAME) || !qdvk_has_ext(pd, VK_EXT_EXTERNAL_MEMORY_HOST_EXTENSION_NAME)) {
        qdvk_log("[VK] QuickDraw: the device cannot import host memory; GWorlds stay on the CPU\n");
        return false;
    }
    const char *ext[] = { VK_KHR_EXTERNAL_MEMORY_EXTENSION_NAME, VK_EXT_EXTERNAL_MEMORY_HOST_EXTENSION_NAME };
    float prio = 1.0f;
    VkDeviceQueueCreateInfo qci = { .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, .queueFamilyIndex = 0, .queueCount = 1, .pQueuePriorities = &prio };
    VkPhysicalDeviceFeatures want;
    memset(&want, 0, sizeof want);
    VkPhysicalDeviceFeatures have;
    vkGetPhysicalDeviceFeatures(pd, &have);
    want.logicOp = have.logicOp;                                        /* QuickDraw's XOR/OR/BIC transfer modes */
    VkDeviceCreateInfo dci = { .sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, .queueCreateInfoCount = 1, .pQueueCreateInfos = &qci,
                               .enabledExtensionCount = 2, .ppEnabledExtensionNames = ext, .pEnabledFeatures = &want };
    if (vkCreateDevice(pd, &dci, NULL, &g_dev) != VK_SUCCESS) return false;
    vkGetDeviceQueue(g_dev, 0, 0, &g_queue);
    VkCommandPoolCreateInfo pci = { .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT,
                                    .queueFamilyIndex = 0 };
    if (!g_queue || vkCreateCommandPool(g_dev, &pci, NULL, &g_pool) != VK_SUCCESS) return false;
    VkCommandBufferAllocateInfo cai = { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, .commandPool = g_pool,
                                        .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY, .commandBufferCount = 1 };
    if (vkAllocateCommandBuffers(g_dev, &cai, &g_cb) != VK_SUCCESS) return false;
    VkFenceCreateInfo fci = { .sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO };
    if (vkCreateFence(g_dev, &fci, NULL, &g_fence) != VK_SUCCESS) return false;
    VkAttachmentDescription att = { .format = VK_FORMAT_B8G8R8A8_UNORM, .samples = VK_SAMPLE_COUNT_1_BIT, .loadOp = VK_ATTACHMENT_LOAD_OP_LOAD,
                                    .storeOp = VK_ATTACHMENT_STORE_OP_STORE, .stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
                                    .stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE, .initialLayout = VK_IMAGE_LAYOUT_GENERAL,
                                    .finalLayout = VK_IMAGE_LAYOUT_GENERAL };
    VkAttachmentReference aref = { 0, VK_IMAGE_LAYOUT_GENERAL };
    VkSubpassDescription subpass = { .pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS, .colorAttachmentCount = 1, .pColorAttachments = &aref };
    VkRenderPassCreateInfo rpci = { .sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO, .attachmentCount = 1, .pAttachments = &att,
                                    .subpassCount = 1, .pSubpasses = &subpass };
    if (vkCreateRenderPass(g_dev, &rpci, NULL, &g_pass) != VK_SUCCESS) return false;

    /* The brush shaders. A device that cannot take them (or logic ops) still does everything above; brushes stay on the CPU. */
    VkPhysicalDeviceFeatures feat;
    vkGetPhysicalDeviceFeatures(pd, &feat);
    VkShaderModuleCreateInfo vsci = { .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = kQDBrushVert_size, .pCode = kQDBrushVert };
    VkShaderModuleCreateInfo fsci = { .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = kQDBrushFrag_size, .pCode = kQDBrushFrag };
    VkPushConstantRange pcr = { VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(QDBrushPush) };
    VkPipelineLayoutCreateInfo plci = { .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .pushConstantRangeCount = 1, .pPushConstantRanges = &pcr };
    g_brushes = feat.logicOp && vkCreateShaderModule(g_dev, &vsci, NULL, &g_vs) == VK_SUCCESS &&
                vkCreateShaderModule(g_dev, &fsci, NULL, &g_fs) == VK_SUCCESS && vkCreatePipelineLayout(g_dev, &plci, NULL, &g_layout) == VK_SUCCESS;

    /* The compositor's layer shaders, a sampler, and one descriptor set per image composited as a layer. Without them translucent
     * layers are blended on the CPU; opaque ones are copies either way. */
    VkShaderModuleCreateInfo cvci = { .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = kQDCompositeVert_size, .pCode = kQDCompositeVert };
    VkShaderModuleCreateInfo cfci = { .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = kQDCompositeFrag_size, .pCode = kQDCompositeFrag };
    VkSamplerCreateInfo smci = { .sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO, .magFilter = VK_FILTER_NEAREST, .minFilter = VK_FILTER_NEAREST,
                                 .addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, .addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
                                 .addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE };
    VkDescriptorSetLayoutBinding dsb = { .binding = 0, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .descriptorCount = 1,
                                         .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT };
    VkDescriptorSetLayoutCreateInfo dslci = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .bindingCount = 1, .pBindings = &dsb };
    VkDescriptorPoolSize dps = { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, QDVK_MAX_IMAGES + 1 };
    VkDescriptorPoolCreateInfo dpci = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, .flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT,
                                        .maxSets = QDVK_MAX_IMAGES + 1, .poolSizeCount = 1, .pPoolSizes = &dps };
    VkPushConstantRange lpcr = { VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(QDLayerPush) };
    g_layers = vkCreateShaderModule(g_dev, &cvci, NULL, &g_cvs) == VK_SUCCESS && vkCreateShaderModule(g_dev, &cfci, NULL, &g_cfs) == VK_SUCCESS &&
               vkCreateSampler(g_dev, &smci, NULL, &g_sampler) == VK_SUCCESS && vkCreateDescriptorSetLayout(g_dev, &dslci, NULL, &g_dsl) == VK_SUCCESS &&
               vkCreateDescriptorPool(g_dev, &dpci, NULL, &g_dpool) == VK_SUCCESS;
    if (g_layers) {
        VkPipelineLayoutCreateInfo lplci = { .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 1, .pSetLayouts = &g_dsl,
                                             .pushConstantRangeCount = 1, .pPushConstantRanges = &lpcr };
        g_layers = vkCreatePipelineLayout(g_dev, &lplci, NULL, &g_clayout) == VK_SUCCESS;
    }

    VkPhysicalDeviceProperties props;
    vkGetPhysicalDeviceProperties(pd, &props);
    char line[128];
    snprintf(line, sizeof line, "[VK] QuickDraw: 32-bit GWorlds and the screen are Vulkan images on the %s\n", props.deviceName);
    qdvk_log(line);
    g_state = 1;
    return true;
}

static void qdvk_release(qdvk_image_t *im) {
    if (im->set) vkFreeDescriptorSets(g_dev, g_dpool, 1, &im->set);
    if (im->fb) vkDestroyFramebuffer(g_dev, im->fb, NULL);
    if (im->view) vkDestroyImageView(g_dev, im->view, NULL);
    if (im->img) vkDestroyImage(g_dev, im->img, NULL);
    if (im->mem) vkFreeMemory(g_dev, im->mem, NULL);
    memset(im, 0, sizeof *im);
}

/* A linear B8G8R8A8 image, over `host` (imported, size host_size) or over new device memory (mapped). */
static bool qdvk_make(uint32_t w, uint32_t h, void *host, VkDeviceSize host_size, qdvk_image_t *out) {
    memset(out, 0, sizeof *out);
    VkImageCreateInfo ci = { .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = VK_IMAGE_TYPE_2D, .format = VK_FORMAT_B8G8R8A8_UNORM,
                             .extent = { w, h, 1 }, .mipLevels = 1, .arrayLayers = 1, .samples = VK_SAMPLE_COUNT_1_BIT,
                             .tiling = VK_IMAGE_TILING_LINEAR, .usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT |
                                      VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                             .sharingMode = VK_SHARING_MODE_EXCLUSIVE, .initialLayout = VK_IMAGE_LAYOUT_PREINITIALIZED };
    if (vkCreateImage(g_dev, &ci, NULL, &out->img) != VK_SUCCESS) return false;
    VkMemoryRequirements req;
    vkGetImageMemoryRequirements(g_dev, out->img, &req);
    VkImportMemoryHostPointerInfoEXT imp = { .sType = VK_STRUCTURE_TYPE_IMPORT_MEMORY_HOST_POINTER_INFO_EXT,
                                             .handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_HOST_ALLOCATION_BIT_EXT, .pHostPointer = host };
    VkMemoryAllocateInfo ai = { .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .pNext = host ? &imp : NULL,
                                .allocationSize = host ? host_size : req.size, .memoryTypeIndex = 0 };
    if (host && host_size < req.size) { qdvk_release(out); return false; }
    if (vkAllocateMemory(g_dev, &ai, NULL, &out->mem) != VK_SUCCESS || vkBindImageMemory(g_dev, out->img, out->mem, 0) != VK_SUCCESS) {
        qdvk_release(out);
        return false;
    }
    void *p = host;
    if (!host && vkMapMemory(g_dev, out->mem, 0, VK_WHOLE_SIZE, 0, &p) != VK_SUCCESS) { qdvk_release(out); return false; }
    VkImageSubresource sub = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0 };
    VkSubresourceLayout lay;
    vkGetImageSubresourceLayout(g_dev, out->img, &sub, &lay);
    out->base = (uint8_t *)p + lay.offset;
    out->size = lay.size;
    out->pitch = lay.rowPitch;
    out->width = w;
    out->height = h;
    return true;
}

Ptr QDVK_NewPixels(SInt16 width, SInt16 height, SInt16 *rowBytes) {
    if (width <= 0 || height <= 0 || !rowBytes || !qdvk_ready()) return NULL;
    for (int i = 0; i < QDVK_MAX_IMAGES; i++) {
        if (g_img[i].img) continue;
        if (!qdvk_make((uint32_t)width, (uint32_t)height, NULL, 0, &g_img[i])) return NULL;
        if (g_img[i].pitch > 0x3FFE) { qdvk_release(&g_img[i]); return NULL; }      /* a PixMap keeps rowBytes in 14 bits */
        *rowBytes = (SInt16)g_img[i].pitch;
        return (Ptr)g_img[i].base;
    }
    return NULL;                                                        /* table full: this GWorld stays in plain memory */
}

Boolean QDVK_DisposePixels(Ptr base) {
    if (!base || g_state <= 0) return false;
    for (int i = 0; i < QDVK_MAX_IMAGES; i++) {
        if (g_img[i].img && g_img[i].base == (uint8_t *)base) { qdvk_release(&g_img[i]); return true; }
    }
    return false;
}

/* The screen as an image over the memory QuickDraw draws into, re-made when the mode or the surface changes. Only the display globals
 * the Toolbox ROM keeps itself are used here (rom_main.c); the copy that asks is already 32-bit to 32-bit. */
static const qdvk_image_t *qdvk_screen(void) {
    if (!framebuffer || !fb_pitch || (fb_pitch & 3u)) return NULL;
    uint32_t rows = desk_height > fb_height ? desk_height : fb_height;
    if (g_screen.img && g_screen.base == (uint8_t *)framebuffer && g_screen.pitch == fb_pitch && g_screen.height == rows) return &g_screen;
    if (g_screen.img) qdvk_release(&g_screen);
    if (!qdvk_make(fb_pitch / 4u, rows, framebuffer, (VkDeviceSize)fb_pitch * rows, &g_screen) || g_screen.pitch != fb_pitch) {
        static bool told;
        if (!told) {
            told = true;
            char line[128];
            snprintf(line, sizeof line, "[VK] QuickDraw: cannot import the screen as an image (%ux%u, pitch %u)\n",
                     (unsigned)(fb_pitch / 4u), (unsigned)rows, (unsigned)fb_pitch);
            qdvk_log(line);
        }
        if (g_screen.img) qdvk_release(&g_screen);
        return NULL;
    }
    return &g_screen;
}

static qdvk_image_t *qdvk_find_ptr_inner(const uint8_t *p, SInt16 rowBytes, int32_t *x0, int32_t *y0);

/* The image the pixels at `p` lie in, and the pixel (x0, y0) `p` points at. The first time pixels are not in a Vulkan image, the log
 * says so (with the pitch), once. */
static qdvk_image_t *qdvk_find_ptr(const uint8_t *p, SInt16 rowBytes, int32_t *x0, int32_t *y0) {
    qdvk_image_t *im = qdvk_find_ptr_inner(p, rowBytes, x0, y0);
    static bool told;
    if (!im && !told) {
        told = true;
        char line[128];
        snprintf(line, sizeof line, "[VK] QuickDraw: pixels at %p (rowBytes %u) are not in a Vulkan image: drawn on the CPU\n",
                 (const void *)p, (unsigned)(UInt16)rowBytes);
        qdvk_log(line);
    }
    return im;
}

static qdvk_image_t *qdvk_find_ptr_inner(const uint8_t *p, SInt16 rowBytes, int32_t *x0, int32_t *y0) {
    qdvk_image_t *hit = NULL;
    for (int i = 0; i < QDVK_MAX_IMAGES && !hit; i++)
        if (g_img[i].img && p >= g_img[i].base && p < g_img[i].base + g_img[i].size) hit = &g_img[i];
    if (!hit) {
        const qdvk_image_t *s = qdvk_screen();
        if (s && p >= s->base && p < s->base + s->size) hit = &g_screen;
    }
    if (!hit || hit->pitch != (VkDeviceSize)(UInt16)rowBytes) return NULL;
    VkDeviceSize off = (VkDeviceSize)(p - hit->base);
    if ((off % hit->pitch) % 4u) return NULL;
    *y0 = (int32_t)(off / hit->pitch);
    *x0 = (int32_t)((off % hit->pitch) / 4u);
    return hit;
}

static const qdvk_image_t *qdvk_find(const BitMap *bm, SInt16 rowBytes, int32_t *x0, int32_t *y0) {
    return qdvk_find_ptr((const uint8_t *)bm->baseAddr, rowBytes, x0, y0);
}

static bool qdvk_submit(void) {
    if (vkEndCommandBuffer(g_cb) != VK_SUCCESS || vkResetFences(g_dev, 1, &g_fence) != VK_SUCCESS) return false;
    VkSubmitInfo si = { .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &g_cb };
    if (vkQueueSubmit(g_queue, 1, &si, g_fence) != VK_SUCCESS) return false;
    return vkWaitForFences(g_dev, 1, &g_fence, VK_TRUE, UINT64_MAX) == VK_SUCCESS;
}

/* The image view an image needs to be an attachment or a layer, made once. */
static bool qdvk_viewable(qdvk_image_t *im) {
    if (im->view) return true;
    VkImageViewCreateInfo vci = { .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = im->img, .viewType = VK_IMAGE_VIEW_TYPE_2D,
                                  .format = VK_FORMAT_B8G8R8A8_UNORM, .subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 } };
    if (vkCreateImageView(g_dev, &vci, NULL, &im->view) != VK_SUCCESS) { im->view = VK_NULL_HANDLE; return false; }
    return true;
}

/* The image view and framebuffer an image needs to be a render-pass attachment, made once. */
static bool qdvk_attachable(qdvk_image_t *im) {
    if (im->fb) return true;
    if (!qdvk_viewable(im)) return false;
    VkFramebufferCreateInfo fci = { .sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO, .renderPass = g_pass, .attachmentCount = 1,
                                    .pAttachments = &im->view, .width = im->width, .height = im->height, .layers = 1 };
    if (vkCreateFramebuffer(g_dev, &fci, NULL, &im->fb) != VK_SUCCESS) { im->fb = VK_NULL_HANDLE; return false; }
    return true;
}

#define QDVK_MAX_RECTS 256

Boolean QDVK_FillRects32(Ptr base, SInt16 rowBytes, const QDVKRect *rects, UInt32 count, UInt32 pixel) {
    if (g_cpu_only) return false;
    if (g_state <= 0 || !base || !rects || !count) return false;
    int32_t x0, y0;
    qdvk_image_t *im = qdvk_find_ptr((const uint8_t *)base, rowBytes, &x0, &y0);
    if (!im || !qdvk_attachable(im)) return false;
    /* The pixel's bytes as B8G8R8A8 channels, so memory ends up byte for byte what the CPU path writes. */
    VkClearAttachment ca = { .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .colorAttachment = 0,
                             .clearValue = { .color = { .float32 = { (float)((pixel >> 16) & 0xFFu) / 255.0f, (float)((pixel >> 8) & 0xFFu) / 255.0f,
                                                                     (float)(pixel & 0xFFu) / 255.0f, (float)(pixel >> 24) / 255.0f } } } };
    for (UInt32 done = 0; done < count; ) {
        VkClearRect cr[QDVK_MAX_RECTS];
        uint32_t n = 0;
        for (; done < count && n < QDVK_MAX_RECTS; done++) {
            int32_t l = x0 + rects[done].left, t = y0 + rects[done].top, r = x0 + rects[done].right, b = y0 + rects[done].bottom;
            if (r <= l || b <= t) continue;
            if (l < 0 || t < 0 || r > (int32_t)im->width || b > (int32_t)im->height) return false;
            cr[n++] = (VkClearRect){ .rect = { { l, t }, { (uint32_t)(r - l), (uint32_t)(b - t) } }, .baseArrayLayer = 0, .layerCount = 1 };
        }
        if (!n) continue;
        VkCommandBufferBeginInfo bi = { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT };
        if (vkBeginCommandBuffer(g_cb, &bi) != VK_SUCCESS) return false;
        VkRenderPassBeginInfo rbi = { .sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, .renderPass = g_pass, .framebuffer = im->fb,
                                      .renderArea = { { 0, 0 }, { im->width, im->height } } };
        vkCmdBeginRenderPass(g_cb, &rbi, VK_SUBPASS_CONTENTS_INLINE);
        vkCmdClearAttachments(g_cb, 1, &ca, n, cr);
        vkCmdEndRenderPass(g_cb);
        if (!qdvk_submit()) return false;
    g_vk_ops++;
    }
    static bool announced;
    if (!announced) { announced = true; qdvk_log("[VK] QuickDraw: first solid fill done on Vulkan (render pass + vkCmdClearAttachments)\n"); }
    return true;
}

Boolean QDVK_PatternRect32(Ptr base, SInt16 rowBytes, SInt32 left, SInt32 top, SInt32 right, SInt32 bottom, const UInt32 tile[64]) {
    if (g_cpu_only) return false;
    if (g_state <= 0 || !base || !tile || right <= left || bottom <= top) return false;
    int32_t x0, y0;
    qdvk_image_t *im = qdvk_find_ptr((const uint8_t *)base, rowBytes, &x0, &y0);
    if (!im) return false;
    int32_t l = x0 + left, t = y0 + top, w = right - left, h = bottom - top;
    if (l < 0 || t < 0 || l + w > (int32_t)im->width || t + h > (int32_t)im->height) return false;
    if (!g_tile.img && !qdvk_make(8, 8, NULL, 0, &g_tile)) return false;
    for (int j = 0; j < 8; j++) memcpy(g_tile.base + (VkDeviceSize)j * g_tile.pitch, &tile[j * 8], 32);   /* host write, then submit */

    VkCommandBufferBeginInfo bi = { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT };
    if (vkBeginCommandBuffer(g_cb, &bi) != VK_SUCCESS) return false;
    VkImageSubresourceLayers layer = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
    VkMemoryBarrier mb = { .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
                           .dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT };
    int32_t cw = w < 8 ? w : 8, ch = h < 8 ? h : 8;
    VkImageCopy c0 = { .srcSubresource = layer, .srcOffset = { 0, 0, 0 }, .dstSubresource = layer, .dstOffset = { l, t, 0 },
                       .extent = { (uint32_t)cw, (uint32_t)ch, 1 } };
    vkCmdCopyImage(g_cb, g_tile.img, VK_IMAGE_LAYOUT_GENERAL, im->img, VK_IMAGE_LAYOUT_GENERAL, 1, &c0);
    while (cw < w) {                                                    /* double across: the copied part is a whole number of tiles */
        int32_t n = cw < w - cw ? cw : w - cw;
        vkCmdPipelineBarrier(g_cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 1, &mb, 0, NULL, 0, NULL);
        VkImageCopy c = { .srcSubresource = layer, .srcOffset = { l, t, 0 }, .dstSubresource = layer, .dstOffset = { l + cw, t, 0 },
                          .extent = { (uint32_t)n, (uint32_t)ch, 1 } };
        vkCmdCopyImage(g_cb, im->img, VK_IMAGE_LAYOUT_GENERAL, im->img, VK_IMAGE_LAYOUT_GENERAL, 1, &c);
        cw += n;
    }
    while (ch < h) {                                                    /* then down */
        int32_t n = ch < h - ch ? ch : h - ch;
        vkCmdPipelineBarrier(g_cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 1, &mb, 0, NULL, 0, NULL);
        VkImageCopy c = { .srcSubresource = layer, .srcOffset = { l, t, 0 }, .dstSubresource = layer, .dstOffset = { l, t + ch, 0 },
                          .extent = { (uint32_t)w, (uint32_t)n, 1 } };
        vkCmdCopyImage(g_cb, im->img, VK_IMAGE_LAYOUT_GENERAL, im->img, VK_IMAGE_LAYOUT_GENERAL, 1, &c);
        ch += n;
    }
    if (!qdvk_submit()) return false;
    g_vk_ops++;
    static bool announced;
    if (!announced) { announced = true; qdvk_log("[VK] QuickDraw: first patterned fill done on Vulkan (tile + doubling vkCmdCopyImage)\n"); }
    return true;
}

Boolean QDVK_CopyBits32(const BitMap *srcBits, const BitMap *dstBits, const Rect *srcRect, const Rect *dstRect,
                        SInt16 srcRowBytes, SInt16 dstRowBytes) {
    if (g_cpu_only) return false;
    if (g_state <= 0 || !srcBits || !dstBits || !srcRect || !dstRect) return false;
    int32_t sx0, sy0, dx0, dy0;
    const qdvk_image_t *s = qdvk_find(srcBits, srcRowBytes, &sx0, &sy0);
    const qdvk_image_t *d = qdvk_find(dstBits, dstRowBytes, &dx0, &dy0);
    if (!s || !d || s == d) {                                           /* within one image the regions may overlap: the CPU handles it */
        static bool told;
        if (!told) {
            told = true;
            char line[128];
            snprintf(line, sizeof line, "[VK] QuickDraw: a 32-bit CopyBits stays on the CPU (%s; screen image %s, pitch %u/%u)\n",
                     !s ? "source is not a Vulkan image" : !d ? "destination is not a Vulkan image" : "source and destination are one image",
                     g_screen.img ? "made" : "not made", (unsigned)fb_pitch, (unsigned)(UInt16)dstRowBytes);
            qdvk_log(line);
        }
        return false;
    }

    int32_t sl = sx0 + (srcRect->left - srcBits->bounds.left), st = sy0 + (srcRect->top - srcBits->bounds.top);
    int32_t sr = sl + (srcRect->right - srcRect->left), sb = st + (srcRect->bottom - srcRect->top);
    int32_t dl = dx0 + (dstRect->left - dstBits->bounds.left), dt = dy0 + (dstRect->top - dstBits->bounds.top);
    int32_t dr = dl + (dstRect->right - dstRect->left), db = dt + (dstRect->bottom - dstRect->top);
    if (sl < 0 || st < 0 || dl < 0 || dt < 0 || sr <= sl || sb <= st || dr <= dl || db <= dt ||
        sr > (int32_t)s->width || sb > (int32_t)s->height || dr > (int32_t)d->width || db > (int32_t)d->height) return false;

    VkCommandBufferBeginInfo bi = { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT };
    if (vkBeginCommandBuffer(g_cb, &bi) != VK_SUCCESS) return false;
    VkImageSubresourceLayers layer = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
    if (sr - sl == dr - dl && sb - st == db - dt) {
        VkImageCopy r = { .srcSubresource = layer, .srcOffset = { sl, st, 0 }, .dstSubresource = layer, .dstOffset = { dl, dt, 0 },
                          .extent = { (uint32_t)(sr - sl), (uint32_t)(sb - st), 1 } };
        vkCmdCopyImage(g_cb, s->img, VK_IMAGE_LAYOUT_GENERAL, d->img, VK_IMAGE_LAYOUT_GENERAL, 1, &r);
    } else {
        VkImageBlit r = { .srcSubresource = layer, .srcOffsets = { { sl, st, 0 }, { sr, sb, 1 } },
                          .dstSubresource = layer, .dstOffsets = { { dl, dt, 0 }, { dr, db, 1 } } };
        vkCmdBlitImage(g_cb, s->img, VK_IMAGE_LAYOUT_GENERAL, d->img, VK_IMAGE_LAYOUT_GENERAL, 1, &r, VK_FILTER_NEAREST);
    }
    if (!qdvk_submit()) return false;
    g_vk_ops++;

    static bool to_screen, offscreen;                                    /* once each: proof in the log that both paths are used */
    if (d == &g_screen && !to_screen) { to_screen = true; qdvk_log("[VK] QuickDraw: first offscreen-to-screen CopyBits done on Vulkan\n"); }
    if (d != &g_screen && !offscreen) { offscreen = true; qdvk_log("[VK] QuickDraw: first offscreen-to-offscreen CopyBits done on Vulkan\n"); }
    return true;
}

static VkPipeline qdvk_brush_pipeline(QDVKOp op) {
    static const VkLogicOp ops[QDVK_OP_COUNT] = { VK_LOGIC_OP_COPY, VK_LOGIC_OP_XOR, VK_LOGIC_OP_OR, VK_LOGIC_OP_AND_INVERTED };
    if (!g_brushes || op >= QDVK_OP_COUNT) return VK_NULL_HANDLE;
    if (g_brush[op]) return g_brush[op];
    VkPipelineShaderStageCreateInfo stages[2] = {
        { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_VERTEX_BIT, .module = g_vs, .pName = "main" },
        { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_FRAGMENT_BIT, .module = g_fs, .pName = "main" } };
    VkPipelineVertexInputStateCreateInfo vin = { .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO };
    VkPipelineInputAssemblyStateCreateInfo ia = { .sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO, .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST };
    VkPipelineViewportStateCreateInfo vps = { .sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO, .viewportCount = 1, .scissorCount = 1 };
    VkPipelineRasterizationStateCreateInfo rs = { .sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO, .polygonMode = VK_POLYGON_MODE_FILL,
                                                  .cullMode = VK_CULL_MODE_NONE, .frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE, .lineWidth = 1.0f };
    VkPipelineMultisampleStateCreateInfo ms = { .sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO, .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT };
    VkPipelineColorBlendAttachmentState cba = { .blendEnable = VK_FALSE, .colorWriteMask = 0xF };
    VkPipelineColorBlendStateCreateInfo cbs = { .sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO, .logicOpEnable = VK_TRUE,
                                                .logicOp = ops[op], .attachmentCount = 1, .pAttachments = &cba };
    VkDynamicState dyn[2] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
    VkPipelineDynamicStateCreateInfo ds = { .sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO, .dynamicStateCount = 2, .pDynamicStates = dyn };
    VkGraphicsPipelineCreateInfo gp = { .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, .stageCount = 2, .pStages = stages,
                                        .pVertexInputState = &vin, .pInputAssemblyState = &ia, .pViewportState = &vps, .pRasterizationState = &rs,
                                        .pMultisampleState = &ms, .pColorBlendState = &cbs, .pDynamicState = &ds, .layout = g_layout, .renderPass = g_pass };
    if (vkCreateGraphicsPipelines(g_dev, VK_NULL_HANDLE, 1, &gp, NULL, &g_brush[op]) != VK_SUCCESS) { g_brush[op] = VK_NULL_HANDLE; return VK_NULL_HANDLE; }
    return g_brush[op];
}

Boolean QDVK_BrushRects32(Ptr base, SInt16 rowBytes, SInt32 qdx, SInt32 qdy, const QDVKRect *rects, UInt32 count,
                          const QDVKBrush *brush, QDVKOp op) {
    if (g_cpu_only) return false;
    if (g_state <= 0 || !base || !rects || !count || !brush) return false;
    VkPipeline pipe = qdvk_brush_pipeline(op);
    if (!pipe) return false;
    int32_t x0, y0;
    qdvk_image_t *im = qdvk_find_ptr((const uint8_t *)base, rowBytes, &x0, &y0);
    if (!im || !qdvk_attachable(im)) return false;
    for (UInt32 i = 0; i < count; i++) {                                /* all inside the image, or none is drawn */
        const QDVKRect *r = &rects[i];
        if (r->right > r->left && r->bottom > r->top &&
            (x0 + r->left < 0 || y0 + r->top < 0 || x0 + r->right > (int32_t)im->width || y0 + r->bottom > (int32_t)im->height)) return false;
    }
    QDBrushPush pc;
    memset(&pc, 0, sizeof pc);
    pc.target[0] = (int32_t)im->width; pc.target[1] = (int32_t)im->height;
    pc.origin[0] = qdx - x0; pc.origin[1] = qdy - y0;
    pc.fg = brush->fg; pc.bg = brush->bg;
    pc.flags = (brush->usePattern ? QDBRUSH_PATTERN : 0u) | (brush->negate ? QDBRUSH_INVERT : 0u);
    for (int k = 0; k < 4; k++) {
        pc.pattern[0] |= (uint32_t)brush->pattern[k] << (8 * k);
        pc.pattern[1] |= (uint32_t)brush->pattern[4 + k] << (8 * k);
    }
    VkCommandBufferBeginInfo bi = { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT };
    if (vkBeginCommandBuffer(g_cb, &bi) != VK_SUCCESS) return false;
    VkRenderPassBeginInfo rbi = { .sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, .renderPass = g_pass, .framebuffer = im->fb,
                                  .renderArea = { { 0, 0 }, { im->width, im->height } } };
    vkCmdBeginRenderPass(g_cb, &rbi, VK_SUBPASS_CONTENTS_INLINE);
    VkViewport vp = { 0.0f, 0.0f, (float)im->width, (float)im->height, 0.0f, 1.0f };
    VkRect2D sc = { { 0, 0 }, { im->width, im->height } };
    vkCmdSetViewport(g_cb, 0, 1, &vp);
    vkCmdSetScissor(g_cb, 0, 1, &sc);
    vkCmdBindPipeline(g_cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
    for (UInt32 i = 0; i < count; i++) {
        const QDVKRect *r = &rects[i];
        if (r->right <= r->left || r->bottom <= r->top) continue;
        pc.rect[0] = x0 + r->left; pc.rect[1] = y0 + r->top; pc.rect[2] = x0 + r->right; pc.rect[3] = y0 + r->bottom;
        vkCmdPushConstants(g_cb, g_layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof pc, &pc);
        vkCmdDraw(g_cb, 6, 1, 0, 0);
    }
    vkCmdEndRenderPass(g_cb);
    if (!qdvk_submit()) return false;
    g_vk_ops++;
    static bool announced;
    if (!announced) { announced = true; qdvk_log("[VK] QuickDraw: first brush drawn by the brush shaders (pipeline, logic op)\n"); }
    return true;
}

/* ---- self-test --------------------------------------------------------------------------------------------------------------------- */

/* ---- compositor (stage 6) ------------------------------------------------------------------------------------------------------ */

static VkPipeline qdvk_over_pipeline(void) {
    if (g_over || !g_layers) return g_over;
    VkPipelineShaderStageCreateInfo stages[2] = {
        { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_VERTEX_BIT, .module = g_cvs, .pName = "main" },
        { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_FRAGMENT_BIT, .module = g_cfs, .pName = "main" } };
    VkPipelineVertexInputStateCreateInfo vin = { .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO };
    VkPipelineInputAssemblyStateCreateInfo ia = { .sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO, .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST };
    VkPipelineViewportStateCreateInfo vps = { .sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO, .viewportCount = 1, .scissorCount = 1 };
    VkPipelineRasterizationStateCreateInfo rs = { .sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO, .polygonMode = VK_POLYGON_MODE_FILL,
                                                  .cullMode = VK_CULL_MODE_NONE, .frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE, .lineWidth = 1.0f };
    VkPipelineMultisampleStateCreateInfo ms = { .sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO, .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT };
    VkPipelineColorBlendAttachmentState over = { .blendEnable = VK_TRUE, .srcColorBlendFactor = VK_BLEND_FACTOR_ONE,
                                                 .dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA, .colorBlendOp = VK_BLEND_OP_ADD,
                                                 .srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE, .dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
                                                 .alphaBlendOp = VK_BLEND_OP_ADD, .colorWriteMask = 0xF };
    VkPipelineColorBlendStateCreateInfo cbs = { .sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO, .attachmentCount = 1, .pAttachments = &over };
    VkDynamicState dyn[2] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
    VkPipelineDynamicStateCreateInfo ds = { .sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO, .dynamicStateCount = 2, .pDynamicStates = dyn };
    VkGraphicsPipelineCreateInfo gp = { .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, .stageCount = 2, .pStages = stages,
                                        .pVertexInputState = &vin, .pInputAssemblyState = &ia, .pViewportState = &vps, .pRasterizationState = &rs,
                                        .pMultisampleState = &ms, .pColorBlendState = &cbs, .pDynamicState = &ds, .layout = g_clayout, .renderPass = g_pass };
    if (vkCreateGraphicsPipelines(g_dev, VK_NULL_HANDLE, 1, &gp, NULL, &g_over) != VK_SUCCESS) g_over = VK_NULL_HANDLE;
    return g_over;
}

/* The descriptor set that shows an image to the layer shader, made once. */
static bool qdvk_layer_set(qdvk_image_t *im) {
    if (im->set) return true;
    if (!qdvk_viewable(im)) return false;
    VkDescriptorSetAllocateInfo ai = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, .descriptorPool = g_dpool, .descriptorSetCount = 1,
                                       .pSetLayouts = &g_dsl };
    if (vkAllocateDescriptorSets(g_dev, &ai, &im->set) != VK_SUCCESS) { im->set = VK_NULL_HANDLE; return false; }
    VkDescriptorImageInfo ii = { .sampler = g_sampler, .imageView = im->view, .imageLayout = VK_IMAGE_LAYOUT_GENERAL };
    VkWriteDescriptorSet wr = { .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = im->set, .dstBinding = 0, .descriptorCount = 1,
                                .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .pImageInfo = &ii };
    vkUpdateDescriptorSets(g_dev, 1, &wr, 0, NULL);
    return true;
}

/* The damage rectangles cut to the layer and to the destination's w x h, in destination pixels; how many are left. */
static uint32_t qdvk_cut_damage(const QDVKLayer *layer, int32_t w, int32_t h, const QDVKRect *damage, uint32_t count, QDVKRect *out) {
    uint32_t n = 0;
    for (uint32_t i = 0; i < count; i++) {
        QDVKRect r = damage[i];
        if (r.left < layer->h) r.left = layer->h;
        if (r.top < layer->v) r.top = layer->v;
        if (r.right > layer->h + layer->width) r.right = layer->h + layer->width;
        if (r.bottom > layer->v + layer->height) r.bottom = layer->v + layer->height;
        if (r.left < 0) r.left = 0;
        if (r.top < 0) r.top = 0;
        if (r.right > w) r.right = w;
        if (r.bottom > h) r.bottom = h;
        if (r.right > r.left && r.bottom > r.top) out[n++] = r;
    }
    return n;
}

/* The CPU's compositing: the same arithmetic as the layer shader and the source-over blend (composite.frag, vk_core.c), in the same
 * order, so either way gives the same bytes. Opaque layers are copies. */
static void qdvk_composite_cpu(uint8_t *dst, uint32_t dst_pitch, const QDVKLayer *layer, const QDVKRect *r, uint32_t n) {
    bool copy = layer->opacity == 255 && !layer->alpha;
    float op = (float)layer->opacity / 255.0f;
    for (uint32_t i = 0; i < n; i++) {
        for (int32_t y = r[i].top; y < r[i].bottom; y++) {
            const uint8_t *s = (const uint8_t *)layer->pixels + (size_t)(y - layer->v) * (UInt16)layer->rowBytes + (size_t)(r[i].left - layer->h) * 4u;
            uint8_t *d = dst + (size_t)y * dst_pitch + (size_t)r[i].left * 4u;
            if (copy) { memmove(d, s, (size_t)(r[i].right - r[i].left) * 4u); continue; }
            for (int32_t x = r[i].left; x < r[i].right; x++, s += 4, d += 4) {
                float c[4];
                for (int k = 0; k < 4; k++) c[k] = (float)s[k] / 255.0f;
                if (!layer->alpha) c[3] = 1.0f;
                for (int k = 0; k < 4; k++) c[k] = c[k] * op;
                for (int k = 0; k < 4; k++) {
                    float v = c[k] * 1.0f + ((float)d[k] / 255.0f) * (1.0f - c[3]);
                    d[k] = !(v > 0.0f) ? 0 : (v >= 1.0f ? 255 : (uint8_t)(v * 255.0f + 0.5f));
                }
            }
        }
    }
}

Boolean QDVK_Composite(Ptr dstBase, SInt16 dstRowBytes, SInt32 dstWidth, SInt32 dstHeight, const QDVKLayer *layer, const QDVKRect *damage,
                       UInt32 count) {
    if (!dstBase || !layer || !layer->pixels || !damage || layer->width <= 0 || layer->height <= 0) return false;
    QDVKRect cut[QDVK_MAX_RECTS];
    if (count > QDVK_MAX_RECTS) return false;
    uint32_t n = qdvk_cut_damage(layer, dstWidth, dstHeight, damage, count, cut);
    if (!n || !layer->opacity) return true;                             /* nothing of it is damaged, or it is invisible */
    bool copy = layer->opacity == 255 && !layer->alpha;

    int32_t dx0, dy0, sx0, sy0;
    qdvk_image_t *d = (g_cpu_only || g_state <= 0) ? NULL : qdvk_find_ptr_inner((const uint8_t *)dstBase, dstRowBytes, &dx0, &dy0);
    qdvk_image_t *s = d ? qdvk_find_ptr_inner((const uint8_t *)layer->pixels, layer->rowBytes, &sx0, &sy0) : NULL;
    VkPipeline over = (s && !copy) ? qdvk_over_pipeline() : VK_NULL_HANDLE;
    bool vk = d && s && s != d && (copy || (over && qdvk_layer_set(s) && qdvk_attachable(d)));
    if (vk) {
        for (uint32_t i = 0; i < n; i++)                                /* all inside both images, or the CPU does it */
            if (dx0 + cut[i].right > (int32_t)d->width || dy0 + cut[i].bottom > (int32_t)d->height ||
                sx0 + cut[i].right - layer->h > (int32_t)s->width || sy0 + cut[i].bottom - layer->v > (int32_t)s->height) vk = false;
    }
    if (!vk) { qdvk_composite_cpu((uint8_t *)dstBase, (UInt16)dstRowBytes, layer, cut, n); return true; }

    VkCommandBufferBeginInfo bi = { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT };
    if (vkBeginCommandBuffer(g_cb, &bi) != VK_SUCCESS) { qdvk_composite_cpu((uint8_t *)dstBase, (UInt16)dstRowBytes, layer, cut, n); return true; }
    if (copy) {
        VkImageSubresourceLayers sub = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
        static VkImageCopy cp[QDVK_MAX_RECTS];                         /* static: kept off the stack (one compositor runs at a time) */
        for (uint32_t i = 0; i < n; i++)
            cp[i] = (VkImageCopy){ .srcSubresource = sub, .srcOffset = { sx0 + cut[i].left - layer->h, sy0 + cut[i].top - layer->v, 0 },
                                   .dstSubresource = sub, .dstOffset = { dx0 + cut[i].left, dy0 + cut[i].top, 0 },
                                   .extent = { (uint32_t)(cut[i].right - cut[i].left), (uint32_t)(cut[i].bottom - cut[i].top), 1 } };
        vkCmdCopyImage(g_cb, s->img, VK_IMAGE_LAYOUT_GENERAL, d->img, VK_IMAGE_LAYOUT_GENERAL, n, cp);
    } else {
        VkRenderPassBeginInfo rbi = { .sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, .renderPass = g_pass, .framebuffer = d->fb,
                                      .renderArea = { { 0, 0 }, { d->width, d->height } } };
        vkCmdBeginRenderPass(g_cb, &rbi, VK_SUBPASS_CONTENTS_INLINE);
        VkViewport vp = { 0.0f, 0.0f, (float)d->width, (float)d->height, 0.0f, 1.0f };
        vkCmdSetViewport(g_cb, 0, 1, &vp);
        vkCmdBindPipeline(g_cb, VK_PIPELINE_BIND_POINT_GRAPHICS, over);
        vkCmdBindDescriptorSets(g_cb, VK_PIPELINE_BIND_POINT_GRAPHICS, g_clayout, 0, 1, &s->set, 0, NULL);
        QDLayerPush pc = { .target = { (int32_t)d->width, (int32_t)d->height }, .offset = { dx0 + layer->h - sx0, dy0 + layer->v - sy0 },
                           .opacity = (float)layer->opacity / 255.0f, .flags = layer->alpha ? QDLAYER_ALPHA : 0u };
        for (uint32_t i = 0; i < n; i++) {
            pc.rect[0] = dx0 + cut[i].left; pc.rect[1] = dy0 + cut[i].top; pc.rect[2] = dx0 + cut[i].right; pc.rect[3] = dy0 + cut[i].bottom;
            VkRect2D sc = { { pc.rect[0], pc.rect[1] }, { (uint32_t)(pc.rect[2] - pc.rect[0]), (uint32_t)(pc.rect[3] - pc.rect[1]) } };
            vkCmdSetScissor(g_cb, 0, 1, &sc);                           /* the damage, exactly */
            vkCmdPushConstants(g_cb, g_clayout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof pc, &pc);
            vkCmdDraw(g_cb, 6, 1, 0, 0);
        }
        vkCmdEndRenderPass(g_cb);
    }
    if (!qdvk_submit()) { qdvk_composite_cpu((uint8_t *)dstBase, (UInt16)dstRowBytes, layer, cut, n); return true; }
    g_vk_ops++;
    static bool told_copy, told_blend, told_screen;
    if (d == &g_screen && !told_screen) { told_screen = true; qdvk_log("[VK] QuickDraw: first layer composited onto the screen on Vulkan (its damage only)\n"); }
    if (copy && !told_copy) { told_copy = true; qdvk_log("[VK] QuickDraw: first opaque layer composited on Vulkan (damage rects, vkCmdCopyImage)\n"); }
    if (!copy && !told_blend) { told_blend = true; qdvk_log("[VK] QuickDraw: first translucent layer composited on Vulkan (layer shader, source-over)\n"); }
    return true;
}

static void qdvk_draw_suite(void) {
    Rect r;
    PenSize(1, 1); PenMode(patCopy); PenPat(&qd.black);
    SetRect(&r, 0, 0, 160, 100);   EraseRect(&r);
    SetRect(&r, 4, 4, 40, 30);     PaintRect(&r);
    SetRect(&r, 10, 8, 70, 40);    FillRect(&r, &qd.gray);
    SetRect(&r, 20, 20, 90, 60);   InvertRect(&r);
    SetRect(&r, 60, 5, 120, 45);   FillOval(&r, &qd.ltGray);
    SetRect(&r, 70, 10, 110, 40);  InvertOval(&r);
    SetRect(&r, 5, 50, 60, 95);    PaintRoundRect(&r, 16, 12);
    SetRect(&r, 10, 55, 55, 90);   InvertRoundRect(&r, 10, 10);
    SetRect(&r, 100, 50, 155, 98); PaintArc(&r, 30, 120); InvertArc(&r, 200, 100); FillArc(&r, 330, 40, &qd.dkGray);
    PenSize(3, 2); PenPat(&qd.gray); PenMode(patXor);                  /* thick XOR lines: stamps overlap */
    MoveTo(2, 2); LineTo(150, 90); MoveTo(150, 5); LineTo(20, 95);
    PenSize(1, 1); PenMode(patOr);  PenPat(&qd.dkGray); MoveTo(0, 70); LineTo(159, 40);
    PenMode(patBic); PenPat(&qd.black); MoveTo(0, 30); LineTo(159, 60);
    PenMode(notPatCopy); PenPat(&qd.ltGray); MoveTo(80, 0); LineTo(80, 99);
    /* Regions that are not rectangles: a ring (a hole cut out) and an L - filled, inverted, painted in OR, framed thick in XOR and
     * framed in not-copy (a frame is the region less its inset by the pen). */
    RgnHandle ring = NewRgn(), part = NewRgn();
    if (ring && part) {
        SetRectRgn(ring, 30, 30, 130, 85); SetRectRgn(part, 50, 45, 100, 70); DiffRgn(ring, part, ring);
        FillRgn(ring, &qd.ltGray);
        InvertRgn(ring);
        SetRectRgn(part, 5, 40, 45, 95);
        RgnHandle foot = NewRgn();
        if (foot) { SetRectRgn(foot, 5, 75, 90, 95); UnionRgn(part, foot, part); DisposeRgn(foot); }
        PenMode(patOr); PenPat(&qd.dkGray); PaintRgn(part);
        PenSize(3, 2); PenMode(patXor); PenPat(&qd.gray); FrameRgn(part);
        PenSize(1, 1); PenMode(notPatCopy); PenPat(&qd.black); FrameRgn(ring);
    }
    if (ring) DisposeRgn(ring);
    if (part) DisposeRgn(part);
    PenMode(patCopy); PenPat(&qd.black); PenSize(1, 1);
}

/* InsetRgn on a ring (a rectangle with a hole): shrinking by (2,3) and growing by (2,3) must give exactly the ring with both rectangles
 * moved that far, point for point. Returns the first point that is wrong, or v = -1. */
static Point qdvk_check_inset(void) {
    Point bad = { -1, -1 };
    RgnHandle ring = NewRgn(), hole = NewRgn();
    if (!ring || !hole) { if (ring) DisposeRgn(ring); if (hole) DisposeRgn(hole); bad.v = 0; bad.h = 0; return bad; }
    for (int grow = 0; grow < 2 && bad.v < 0; grow++) {
        SInt16 d = grow ? -1 : 1;
        SetRectRgn(ring, 30, 30, 130, 85); SetRectRgn(hole, 50, 45, 100, 70); DiffRgn(ring, hole, ring);
        InsetRgn(ring, (SInt16)(2 * d), (SInt16)(3 * d));
        Rect outer, inner;
        SetRect(&outer, 30, 30, 130, 85); InsetRect(&outer, (SInt16)(2 * d), (SInt16)(3 * d));
        SetRect(&inner, 50, 45, 100, 70); InsetRect(&inner, (SInt16)(-2 * d), (SInt16)(-3 * d));
        for (SInt16 y = 20; y < 95 && bad.v < 0; y++)
            for (SInt16 x = 20; x < 140; x++) {
                Point p = { y, x };
                if (PtInRgn(p, ring) != (PtInRect(p, &outer) && !PtInRect(p, &inner))) { bad = p; break; }
            }
    }
    DisposeRgn(ring);
    DisposeRgn(hole);
    return bad;
}

/* Drawn into two 32-bit GWorlds: one with Vulkan, one with every entry point here declining so the CPU loops draw it. */
void QDVK_SelfTest(void) {
    GWorldPtr gw[2] = { NULL, NULL };
    uint8_t *px[2] = { NULL, NULL };
    uint32_t rb[2] = { 0, 0 };
    GrafPtr save;
    GetPort(&save);
    CGrafPtr saveWorld;
    GDHandle saveDev;
    GetGWorld(&saveWorld, &saveDev);
    Rect bounds;
    SetRect(&bounds, 0, 0, 160, 100);
    char line[160];
    uint32_t used = 0;
    for (int side = 0; side < 2; side++) {
        if (NewGWorld(&gw[side], 32, &bounds, NULL, NULL, 0) != noErr || !gw[side]) {
            qdvk_log("[VK] QuickDraw A/B self-test: no GWorld\n");
            if (side) DisposeGWorld(gw[0]);
            SetPort(save);
            return;
        }
        PixMapPtr pm = *gw[side]->portPixMap;
        px[side] = (uint8_t *)pm->baseAddr;
        rb[side] = (uint32_t)(pm->rowBytes & 0x3FFF);
        SetGWorld(gw[side], NULL);
        uint32_t before = g_vk_ops;
        g_cpu_only = side == 1;
        qdvk_draw_suite();
        g_cpu_only = false;
        if (side == 0) used = g_vk_ops - before;
    }

    /* Over each, two layers: an opaque one (a copy) and one with premultiplied alpha at 60% opacity; the damage runs off the edge. */
    GWorldPtr lw = NULL;
    Rect lbounds;
    SetRect(&lbounds, 0, 0, 64, 48);
    if (NewGWorld(&lw, 32, &lbounds, NULL, NULL, 0) == noErr && lw) {
        PixMapPtr lpm = *lw->portPixMap;
        uint8_t *lp = (uint8_t *)lpm->baseAddr;
        uint32_t lrb = (uint32_t)(lpm->rowBytes & 0x3FFF);
        for (uint32_t y = 0; y < 48; y++)
            for (uint32_t x = 0; x < 64; x++) {
                uint32_t a = (x * 4u) & 0xFFu, c[3] = { y * 5u, x * 3u, (x + y) * 2u };
                uint8_t *q = lp + y * lrb + x * 4u;
                for (int k = 0; k < 3; k++) q[k] = (uint8_t)(c[k] < a ? c[k] : a);   /* premultiplied: no channel above alpha */
                q[3] = (uint8_t)a;
            }
        static const QDVKRect dmg[3] = { { 10, 10, 50, 40 }, { 60, 30, 120, 90 }, { 150, 90, 170, 110 } };
        QDVKLayer opaque = { (Ptr)lp, (SInt16)lrb, 64, 48, 4, 4, 255, false };
        QDVKLayer glass = { (Ptr)lp, (SInt16)lrb, 64, 48, 40, 20, 153, true };
        for (int side = 0; side < 2; side++) {
            uint32_t before = g_vk_ops;
            g_cpu_only = side == 1;
            QDVK_Composite((Ptr)px[side], (SInt16)rb[side], 160, 100, &opaque, dmg, 3);
            QDVK_Composite((Ptr)px[side], (SInt16)rb[side], 160, 100, &glass, dmg, 3);
            g_cpu_only = false;
            if (side == 0) used += g_vk_ops - before;
        }
        DisposeGWorld(lw);
    }
    SetGWorld(saveWorld, saveDev);
    SetPort(save);

    uint32_t diff = 0, fx = 0, fy = 0, va = 0, vb = 0, inked = 0;
    for (uint32_t y = 0; y < 100; y++)
        for (uint32_t x = 0; x < 160; x++) {
            uint32_t pa, pb;
            memcpy(&pa, px[0] + y * rb[0] + x * 4u, 4);
            memcpy(&pb, px[1] + y * rb[1] + x * 4u, 4);
            if (pa != pb && diff++ == 0) { fx = x; fy = y; va = pa; vb = pb; }
            if ((pa & 0x00FFFFFFu) != 0x00FFFFFFu) inked++;
        }
    if (inked < 1000) snprintf(line, sizeof line, "[VK] QuickDraw A/B self-test FAILED: only %u pixels drawn into the GWorld\n", (unsigned)inked);
    else if (!used) snprintf(line, sizeof line, "[VK] QuickDraw A/B self-test: Vulkan was not used (nothing to compare)\n");
    else if (diff) snprintf(line, sizeof line, "[VK] QuickDraw A/B self-test FAILED: %u pixels differ, first at (%u,%u): Vulkan %08x, CPU %08x\n",
                            (unsigned)diff, (unsigned)fx, (unsigned)fy, (unsigned)va, (unsigned)vb);
    else snprintf(line, sizeof line, "[VK] QuickDraw A/B self-test passed: %u Vulkan operations, all 16000 pixels (%u inked) identical to the CPU drawing\n", (unsigned)used, (unsigned)inked);
    qdvk_log(line);
    Point bad = qdvk_check_inset();
    if (bad.v < 0) snprintf(line, sizeof line, "[VK] regions: InsetRgn of a ring exact both ways\n");
    else snprintf(line, sizeof line, "[VK] regions: InsetRgn FAILED at (%d,%d)\n", bad.h, bad.v);
    qdvk_log(line);
    for (int side = 0; side < 2; side++) DisposeGWorld(gw[side]);
}

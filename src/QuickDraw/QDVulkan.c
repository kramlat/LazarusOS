/*
 * QDVulkan.c - QuickDraw's pixels on Vulkan (see include/QuickDraw/QDVulkan.h)
 *
 * One Vulkan device, queue, command buffer and fence serve all of QuickDraw, made the first time a 32-bit GWorld is created. A copy is
 * recorded, submitted and waited for at once: CopyBits returns with the pixels in place, as QuickDraw callers expect.
 */
#include "QuickDraw/QDVulkan.h"
#include "vulkan/vk_lazarus.h"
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
    VkImageView view;           /* made the first time the image is drawn into through a render pass */
    VkFramebuffer fb;
} qdvk_image_t;

static int g_state;                 /* 0 not tried yet, 1 ready, -1 unavailable */
static VkInstance g_inst;
static VkDevice g_dev;
static VkQueue g_queue;
static VkCommandPool g_pool;
static VkCommandBuffer g_cb;
static VkFence g_fence;
static VkRenderPass g_pass;     /* one colour attachment, contents kept (load/store) */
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
    VkDeviceCreateInfo dci = { .sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, .queueCreateInfoCount = 1, .pQueueCreateInfos = &qci,
                               .enabledExtensionCount = 2, .ppEnabledExtensionNames = ext };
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

    VkPhysicalDeviceProperties props;
    vkGetPhysicalDeviceProperties(pd, &props);
    char line[128];
    snprintf(line, sizeof line, "[VK] QuickDraw: 32-bit GWorlds and the screen are Vulkan images on the %s\n", props.deviceName);
    qdvk_log(line);
    g_state = 1;
    return true;
}

static void qdvk_release(qdvk_image_t *im) {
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
                             .tiling = VK_IMAGE_TILING_LINEAR, .usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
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

/* The image the pixels at `p` lie in, and the pixel (x0, y0) `p` points at. */
static qdvk_image_t *qdvk_find_ptr(const uint8_t *p, SInt16 rowBytes, int32_t *x0, int32_t *y0) {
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

/* The image view and framebuffer an image needs to be a render-pass attachment, made once. */
static bool qdvk_attachable(qdvk_image_t *im) {
    if (im->fb) return true;
    VkImageViewCreateInfo vci = { .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = im->img, .viewType = VK_IMAGE_VIEW_TYPE_2D,
                                  .format = VK_FORMAT_B8G8R8A8_UNORM, .subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 } };
    if (!im->view && vkCreateImageView(g_dev, &vci, NULL, &im->view) != VK_SUCCESS) { im->view = VK_NULL_HANDLE; return false; }
    VkFramebufferCreateInfo fci = { .sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO, .renderPass = g_pass, .attachmentCount = 1,
                                    .pAttachments = &im->view, .width = im->width, .height = im->height, .layers = 1 };
    if (vkCreateFramebuffer(g_dev, &fci, NULL, &im->fb) != VK_SUCCESS) { im->fb = VK_NULL_HANDLE; return false; }
    return true;
}

#define QDVK_MAX_RECTS 256

Boolean QDVK_FillRects32(Ptr base, SInt16 rowBytes, const QDVKRect *rects, UInt32 count, UInt32 pixel) {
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
    }
    static bool announced;
    if (!announced) { announced = true; qdvk_log("[VK] QuickDraw: first solid fill done on Vulkan (render pass + vkCmdClearAttachments)\n"); }
    return true;
}

Boolean QDVK_PatternRect32(Ptr base, SInt16 rowBytes, SInt32 left, SInt32 top, SInt32 right, SInt32 bottom, const UInt32 tile[64]) {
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
    static bool announced;
    if (!announced) { announced = true; qdvk_log("[VK] QuickDraw: first patterned fill done on Vulkan (tile + doubling vkCmdCopyImage)\n"); }
    return true;
}

Boolean QDVK_CopyBits32(const BitMap *srcBits, const BitMap *dstBits, const Rect *srcRect, const Rect *dstRect,
                        SInt16 srcRowBytes, SInt16 dstRowBytes) {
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

    static bool to_screen, offscreen;                                    /* once each: proof in the log that both paths are used */
    if (d == &g_screen && !to_screen) { to_screen = true; qdvk_log("[VK] QuickDraw: first offscreen-to-screen CopyBits done on Vulkan\n"); }
    if (d != &g_screen && !offscreen) { offscreen = true; qdvk_log("[VK] QuickDraw: first offscreen-to-offscreen CopyBits done on Vulkan\n"); }
    return true;
}

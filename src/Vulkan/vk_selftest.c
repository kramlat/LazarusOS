/*
 * vk_selftest.c - proof at startup that the Vulkan layer works, through the public API only
 *
 * Two 64x32 images in different formats: A cleared red, B cleared blue; a 16x16 copy from A into B at (8,8); a 2x2 corner of A blitted
 * (scaled) into B's 8x8 block at (40,0), and a format-converting blit of A's red into the top-left of a third, RGBA, image. Then the
 * pixels are read back through mapped memory. The result is one [VK] line in the log.
 */
#include "vulkan/vk_lazarus.h"
#include "System71StdLib.h"
#include <stdio.h>
#include <string.h>

static bool px_is(const uint8_t *base, VkDeviceSize pitch, uint32_t x, uint32_t y, const uint8_t want[4]) {
    return memcmp(base + y * pitch + x * 4, want, 4) == 0;
}

static VkResult make_image(VkDevice dev, VkFormat fmt, VkImage *img, VkDeviceMemory *mem) {
    VkImageCreateInfo ci = { .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = VK_IMAGE_TYPE_2D, .format = fmt,
                             .extent = { 64, 32, 1 }, .mipLevels = 1, .arrayLayers = 1, .samples = VK_SAMPLE_COUNT_1_BIT,
                             .tiling = VK_IMAGE_TILING_LINEAR,
                             .usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                             .sharingMode = VK_SHARING_MODE_EXCLUSIVE, .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED };
    VkResult r = vkCreateImage(dev, &ci, NULL, img);
    if (r != VK_SUCCESS) return r;
    VkMemoryRequirements req;
    vkGetImageMemoryRequirements(dev, *img, &req);
    VkMemoryAllocateInfo ai = { .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = req.size, .memoryTypeIndex = 0 };
    r = vkAllocateMemory(dev, &ai, NULL, mem);
    if (r != VK_SUCCESS) return r;
    return vkBindImageMemory(dev, *img, *mem, 0);
}

static const char *run(char *detail, size_t detail_len) {
    VkInstance inst = VK_NULL_HANDLE;
    VkApplicationInfo app = { .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO, .pApplicationName = "LazarusOS self-test", .apiVersion = VK_API_VERSION_1_0 };
    VkInstanceCreateInfo ici = { .sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, .pApplicationInfo = &app };
    if (vkCreateInstance(&ici, NULL, &inst) != VK_SUCCESS) return "vkCreateInstance";

    uint32_t n = 0;
    VkPhysicalDevice pd = VK_NULL_HANDLE;
    if (vkEnumeratePhysicalDevices(inst, &n, NULL) != VK_SUCCESS || n < 1) return "vkEnumeratePhysicalDevices (count)";
    n = 1;
    if (vkEnumeratePhysicalDevices(inst, &n, &pd) != VK_SUCCESS) return "vkEnumeratePhysicalDevices";
    VkPhysicalDeviceProperties props;
    vkGetPhysicalDeviceProperties(pd, &props);
    VkQueueFamilyProperties qf;
    uint32_t qn = 1;
    vkGetPhysicalDeviceQueueFamilyProperties(pd, &qn, &qf);
    if (!(qf.queueFlags & VK_QUEUE_TRANSFER_BIT)) return "queue family without transfer";
    VkPhysicalDeviceMemoryProperties mp;
    vkGetPhysicalDeviceMemoryProperties(pd, &mp);
    if (!(mp.memoryTypes[0].propertyFlags & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT)) return "memory type not host-visible";
    VkFormatProperties fp;
    vkGetPhysicalDeviceFormatProperties(pd, VK_FORMAT_B8G8R8A8_UNORM, &fp);
    if (!(fp.linearTilingFeatures & VK_FORMAT_FEATURE_BLIT_DST_BIT)) return "B8G8R8A8 not blittable";

    float prio = 1.0f;
    VkDeviceQueueCreateInfo qci = { .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, .queueFamilyIndex = 0, .queueCount = 1, .pQueuePriorities = &prio };
    VkDeviceCreateInfo dci = { .sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, .queueCreateInfoCount = 1, .pQueueCreateInfos = &qci };
    VkDevice dev = VK_NULL_HANDLE;
    if (vkCreateDevice(pd, &dci, NULL, &dev) != VK_SUCCESS) return "vkCreateDevice";
    VkQueue q = VK_NULL_HANDLE;
    vkGetDeviceQueue(dev, 0, 0, &q);
    if (!q) return "vkGetDeviceQueue";

    VkImage a = VK_NULL_HANDLE, b = VK_NULL_HANDLE, c = VK_NULL_HANDLE;
    VkDeviceMemory am = VK_NULL_HANDLE, bm = VK_NULL_HANDLE, cm = VK_NULL_HANDLE;
    if (make_image(dev, VK_FORMAT_B8G8R8A8_UNORM, &a, &am) != VK_SUCCESS) return "image A";
    if (make_image(dev, VK_FORMAT_B8G8R8A8_UNORM, &b, &bm) != VK_SUCCESS) return "image B";
    if (make_image(dev, VK_FORMAT_R8G8B8A8_UNORM, &c, &cm) != VK_SUCCESS) return "image C";

    VkCommandPoolCreateInfo pci = { .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, .queueFamilyIndex = 0 };
    VkCommandPool pool = VK_NULL_HANDLE;
    if (vkCreateCommandPool(dev, &pci, NULL, &pool) != VK_SUCCESS) return "vkCreateCommandPool";
    VkCommandBufferAllocateInfo cai = { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, .commandPool = pool,
                                        .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY, .commandBufferCount = 1 };
    VkCommandBuffer cb = VK_NULL_HANDLE;
    if (vkAllocateCommandBuffers(dev, &cai, &cb) != VK_SUCCESS) return "vkAllocateCommandBuffers";

    VkCommandBufferBeginInfo bi = { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT };
    if (vkBeginCommandBuffer(cb, &bi) != VK_SUCCESS) return "vkBeginCommandBuffer";
    VkImageSubresourceRange all = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
    VkImageSubresourceLayers layer = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
    VkClearColorValue red = { .float32 = { 1.0f, 0.0f, 0.0f, 1.0f } }, blue = { .float32 = { 0.0f, 0.0f, 1.0f, 1.0f } };
    vkCmdClearColorImage(cb, a, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &red, 1, &all);
    vkCmdClearColorImage(cb, b, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &blue, 1, &all);
    vkCmdClearColorImage(cb, c, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &blue, 1, &all);
    VkImageMemoryBarrier bar = { .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
                                 .dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT, .oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                 .newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                                 .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .image = a, .subresourceRange = all };
    vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 1, &bar);
    VkImageCopy cp = { .srcSubresource = layer, .srcOffset = { 0, 0, 0 }, .dstSubresource = layer, .dstOffset = { 8, 8, 0 }, .extent = { 16, 16, 1 } };
    vkCmdCopyImage(cb, a, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, b, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &cp);
    VkImageBlit bl = { .srcSubresource = layer, .srcOffsets = { { 0, 0, 0 }, { 2, 2, 1 } },
                       .dstSubresource = layer, .dstOffsets = { { 40, 0, 0 }, { 48, 8, 1 } } };
    vkCmdBlitImage(cb, a, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, b, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &bl, VK_FILTER_NEAREST);
    VkImageBlit conv = { .srcSubresource = layer, .srcOffsets = { { 0, 0, 0 }, { 4, 4, 1 } },
                         .dstSubresource = layer, .dstOffsets = { { 0, 0, 0 }, { 4, 4, 1 } } };
    vkCmdBlitImage(cb, a, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, c, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &conv, VK_FILTER_NEAREST);
    if (vkEndCommandBuffer(cb) != VK_SUCCESS) return "vkEndCommandBuffer";

    VkFenceCreateInfo fci = { .sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO };
    VkFence fence = VK_NULL_HANDLE;
    if (vkCreateFence(dev, &fci, NULL, &fence) != VK_SUCCESS) return "vkCreateFence";
    if (vkGetFenceStatus(dev, fence) != VK_NOT_READY) return "new fence already signalled";
    VkSubmitInfo si = { .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &cb };
    if (vkQueueSubmit(q, 1, &si, fence) != VK_SUCCESS) return "vkQueueSubmit";
    if (vkWaitForFences(dev, 1, &fence, VK_TRUE, UINT64_MAX) != VK_SUCCESS) return "vkWaitForFences";
    if (vkQueueWaitIdle(q) != VK_SUCCESS || vkDeviceWaitIdle(dev) != VK_SUCCESS) return "wait idle";

    /* A render pass over C, and a 4x4 rectangle cleared green inside it with vkCmdClearAttachments. */
    VkImageViewCreateInfo vci = { .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = c, .viewType = VK_IMAGE_VIEW_TYPE_2D,
                                  .format = VK_FORMAT_R8G8B8A8_UNORM, .subresourceRange = all };
    VkImageView view = VK_NULL_HANDLE;
    if (vkCreateImageView(dev, &vci, NULL, &view) != VK_SUCCESS) return "vkCreateImageView";
    VkAttachmentDescription att = { .format = VK_FORMAT_R8G8B8A8_UNORM, .samples = VK_SAMPLE_COUNT_1_BIT, .loadOp = VK_ATTACHMENT_LOAD_OP_LOAD,
                                    .storeOp = VK_ATTACHMENT_STORE_OP_STORE, .stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
                                    .stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE, .initialLayout = VK_IMAGE_LAYOUT_GENERAL,
                                    .finalLayout = VK_IMAGE_LAYOUT_GENERAL };
    VkAttachmentReference aref = { 0, VK_IMAGE_LAYOUT_GENERAL };
    VkSubpassDescription subpass = { .pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS, .colorAttachmentCount = 1, .pColorAttachments = &aref };
    VkRenderPassCreateInfo rpci = { .sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO, .attachmentCount = 1, .pAttachments = &att,
                                    .subpassCount = 1, .pSubpasses = &subpass };
    VkRenderPass rp = VK_NULL_HANDLE;
    if (vkCreateRenderPass(dev, &rpci, NULL, &rp) != VK_SUCCESS) return "vkCreateRenderPass";
    VkFramebufferCreateInfo fbci = { .sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO, .renderPass = rp, .attachmentCount = 1,
                                     .pAttachments = &view, .width = 64, .height = 32, .layers = 1 };
    VkFramebuffer fb = VK_NULL_HANDLE;
    if (vkCreateFramebuffer(dev, &fbci, NULL, &fb) != VK_SUCCESS) return "vkCreateFramebuffer";
    if (vkBeginCommandBuffer(cb, &bi) != VK_SUCCESS) return "vkBeginCommandBuffer (render pass)";
    VkRenderPassBeginInfo rbi = { .sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, .renderPass = rp, .framebuffer = fb,
                                  .renderArea = { { 0, 0 }, { 64, 32 } } };
    vkCmdBeginRenderPass(cb, &rbi, VK_SUBPASS_CONTENTS_INLINE);
    VkClearAttachment ca = { .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .colorAttachment = 0,
                             .clearValue = { .color = { .float32 = { 0.0f, 1.0f, 0.0f, 1.0f } } } };
    VkClearRect cr = { .rect = { { 8, 8 }, { 4, 4 } }, .baseArrayLayer = 0, .layerCount = 1 };
    vkCmdClearAttachments(cb, 1, &ca, 1, &cr);
    vkCmdEndRenderPass(cb);
    if (vkEndCommandBuffer(cb) != VK_SUCCESS || vkResetFences(dev, 1, &fence) != VK_SUCCESS) return "vkEndCommandBuffer (render pass)";
    if (vkQueueSubmit(q, 1, &si, fence) != VK_SUCCESS || vkWaitForFences(dev, 1, &fence, VK_TRUE, UINT64_MAX) != VK_SUCCESS) return "submit (render pass)";

    VkImageSubresource sub = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0 };
    VkSubresourceLayout lb, lc;
    vkGetImageSubresourceLayout(dev, b, &sub, &lb);
    vkGetImageSubresourceLayout(dev, c, &sub, &lc);
    void *pb = NULL, *pc = NULL;
    if (vkMapMemory(dev, bm, 0, VK_WHOLE_SIZE, 0, &pb) != VK_SUCCESS || vkMapMemory(dev, cm, 0, VK_WHOLE_SIZE, 0, &pc) != VK_SUCCESS) return "vkMapMemory";
    static const uint8_t bgra_red[4] = { 0, 0, 255, 255 }, bgra_blue[4] = { 255, 0, 0, 255 };
    static const uint8_t rgba_red[4] = { 255, 0, 0, 255 }, rgba_blue[4] = { 0, 0, 255, 255 }, rgba_green[4] = { 0, 255, 0, 255 };
    const uint8_t *B = (const uint8_t *)pb, *C = (const uint8_t *)pc;
    const char *bad = NULL;
    if (!px_is(B, lb.rowPitch, 0, 0, bgra_blue)) bad = "clear";
    else if (!px_is(B, lb.rowPitch, 8, 8, bgra_red) || !px_is(B, lb.rowPitch, 23, 23, bgra_red) || !px_is(B, lb.rowPitch, 24, 24, bgra_blue)) bad = "copy";
    else if (!px_is(B, lb.rowPitch, 44, 4, bgra_red) || !px_is(B, lb.rowPitch, 48, 4, bgra_blue)) bad = "blit";
    else if (!px_is(C, lc.rowPitch, 1, 1, rgba_red) || !px_is(C, lc.rowPitch, 5, 5, rgba_blue)) bad = "format-converting blit";
    else if (!px_is(C, lc.rowPitch, 9, 9, rgba_green) || !px_is(C, lc.rowPitch, 12, 12, rgba_blue)) bad = "render pass clear";
    vkUnmapMemory(dev, bm);
    vkUnmapMemory(dev, cm);

    if (vkResetFences(dev, 1, &fence) != VK_SUCCESS || vkGetFenceStatus(dev, fence) != VK_NOT_READY) bad = bad ? bad : "vkResetFences";
    if (vkResetCommandBuffer(cb, 0) != VK_SUCCESS) bad = bad ? bad : "vkResetCommandBuffer";
    vkDestroyFramebuffer(dev, fb, NULL);
    vkDestroyRenderPass(dev, rp, NULL);
    vkDestroyImageView(dev, view, NULL);
    vkDestroyFence(dev, fence, NULL);
    vkFreeCommandBuffers(dev, pool, 1, &cb);
    vkDestroyCommandPool(dev, pool, NULL);
    vkDestroyImage(dev, a, NULL); vkDestroyImage(dev, b, NULL); vkDestroyImage(dev, c, NULL);
    vkFreeMemory(dev, am, NULL); vkFreeMemory(dev, bm, NULL); vkFreeMemory(dev, cm, NULL);
    vkDestroyDevice(dev, NULL);
    vkDestroyInstance(inst, NULL);
    snprintf(detail, detail_len, "%s, Vulkan %u.%u", props.deviceName, (unsigned)VK_API_VERSION_MAJOR(props.apiVersion),
             (unsigned)VK_API_VERSION_MINOR(props.apiVersion));
    return bad;
}

void VK_SelfTest(void) {
    char detail[96] = "", line[160];
    const char *failed = run(detail, sizeof detail);
    if (failed) snprintf(line, sizeof line, "[VK] self-test FAILED at: %s\n", failed);
    else snprintf(line, sizeof line, "[VK] self-test passed (%s): clear, copy, scaled blit, format-converting blit, render-pass clear\n", detail);
    serial_puts(line);                                                  /* serial_printf drops tags it does not know */
}

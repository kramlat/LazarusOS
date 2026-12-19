/*
 * vk_selftest.c - proof at startup that the Vulkan layer works, through the public API only
 *
 * Two 64x32 images in different formats: A cleared red, B cleared blue; a 16x16 copy from A into B at (8,8); a 2x2 corner of A blitted
 * (scaled) into B's 8x8 block at (40,0), and a format-converting blit of A's red into the top-left of a third, RGBA, image; then
 * render passes: a clear, QuickDraw brush pipelines (logic ops), and a compositor layer (B sampled through a descriptor set, blended
 * at half opacity over C). Then the pixels are read back through mapped memory. The result is one [VK] line in the log.
 */
#include "vulkan/vk_lazarus.h"
#include "QuickDraw/QDBrush.h"
#include "gen/qd_brush_spv.h"
#include "gen/qd_composite_spv.h"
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
    VkResult er = vkEnumeratePhysicalDevices(inst, &n, &pd);                 /* the first is the CPU device: the one tested here */
    if (er != VK_SUCCESS && er != VK_INCOMPLETE) return "vkEnumeratePhysicalDevices";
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

    /* A pipeline with QuickDraw's brush shaders on A (B8G8R8A8, all red): an XOR rectangle and a patterned (copy) one. */
    VkShaderModuleCreateInfo vsci = { .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = kQDBrushVert_size, .pCode = kQDBrushVert };
    VkShaderModuleCreateInfo fsci = { .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = kQDBrushFrag_size, .pCode = kQDBrushFrag };
    VkShaderModule vsm = VK_NULL_HANDLE, fsm = VK_NULL_HANDLE;
    if (vkCreateShaderModule(dev, &vsci, NULL, &vsm) != VK_SUCCESS || vkCreateShaderModule(dev, &fsci, NULL, &fsm) != VK_SUCCESS) return "vkCreateShaderModule";
    VkPushConstantRange pcr = { VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(QDBrushPush) };
    VkPipelineLayoutCreateInfo plci = { .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .pushConstantRangeCount = 1, .pPushConstantRanges = &pcr };
    VkPipelineLayout layout = VK_NULL_HANDLE;
    if (vkCreatePipelineLayout(dev, &plci, NULL, &layout) != VK_SUCCESS) return "vkCreatePipelineLayout";
    VkAttachmentDescription attA = att;
    attA.format = VK_FORMAT_B8G8R8A8_UNORM;
    VkRenderPassCreateInfo rpciA = rpci;
    rpciA.pAttachments = &attA;
    VkRenderPass rpA = VK_NULL_HANDLE;
    if (vkCreateRenderPass(dev, &rpciA, NULL, &rpA) != VK_SUCCESS) return "vkCreateRenderPass (B8G8R8A8)";
    VkImageViewCreateInfo vciA = vci;
    vciA.image = a; vciA.format = VK_FORMAT_B8G8R8A8_UNORM;
    VkImageView viewA = VK_NULL_HANDLE;
    if (vkCreateImageView(dev, &vciA, NULL, &viewA) != VK_SUCCESS) return "vkCreateImageView (A)";
    VkFramebufferCreateInfo fbciA = fbci;
    fbciA.renderPass = rpA; fbciA.pAttachments = &viewA;
    VkFramebuffer fbA = VK_NULL_HANDLE;
    if (vkCreateFramebuffer(dev, &fbciA, NULL, &fbA) != VK_SUCCESS) return "vkCreateFramebuffer (A)";
    VkPipelineShaderStageCreateInfo stages[2] = {
        { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_VERTEX_BIT, .module = vsm, .pName = "main" },
        { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_FRAGMENT_BIT, .module = fsm, .pName = "main" } };
    VkPipelineVertexInputStateCreateInfo vin = { .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO };
    VkPipelineInputAssemblyStateCreateInfo ia = { .sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO, .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST };
    VkPipelineViewportStateCreateInfo vps = { .sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO, .viewportCount = 1, .scissorCount = 1 };
    VkPipelineRasterizationStateCreateInfo rs = { .sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO, .polygonMode = VK_POLYGON_MODE_FILL,
                                                  .cullMode = VK_CULL_MODE_NONE, .frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE, .lineWidth = 1.0f };
    VkPipelineMultisampleStateCreateInfo ms = { .sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO, .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT };
    VkPipelineColorBlendAttachmentState cba = { .blendEnable = VK_FALSE, .colorWriteMask = 0xF };
    VkPipelineColorBlendStateCreateInfo cbs = { .sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO, .logicOpEnable = VK_TRUE,
                                                .logicOp = VK_LOGIC_OP_XOR, .attachmentCount = 1, .pAttachments = &cba };
    VkDynamicState dyn[2] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
    VkPipelineDynamicStateCreateInfo ds = { .sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO, .dynamicStateCount = 2, .pDynamicStates = dyn };
    VkGraphicsPipelineCreateInfo gp = { .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, .stageCount = 2, .pStages = stages,
                                        .pVertexInputState = &vin, .pInputAssemblyState = &ia, .pViewportState = &vps, .pRasterizationState = &rs,
                                        .pMultisampleState = &ms, .pColorBlendState = &cbs, .pDynamicState = &ds, .layout = layout, .renderPass = rpA };
    VkPipeline pxor = VK_NULL_HANDLE, pcopy = VK_NULL_HANDLE;
    if (vkCreateGraphicsPipelines(dev, VK_NULL_HANDLE, 1, &gp, NULL, &pxor) != VK_SUCCESS) return "vkCreateGraphicsPipelines (XOR)";
    cbs.logicOp = VK_LOGIC_OP_COPY;
    if (vkCreateGraphicsPipelines(dev, VK_NULL_HANDLE, 1, &gp, NULL, &pcopy) != VK_SUCCESS) return "vkCreateGraphicsPipelines (copy)";
    if (vkBeginCommandBuffer(cb, &bi) != VK_SUCCESS) return "vkBeginCommandBuffer (brush)";
    VkRenderPassBeginInfo rbiA = { .sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, .renderPass = rpA, .framebuffer = fbA,
                                   .renderArea = { { 0, 0 }, { 64, 32 } } };
    vkCmdBeginRenderPass(cb, &rbiA, VK_SUBPASS_CONTENTS_INLINE);
    VkViewport vp = { 0.0f, 0.0f, 64.0f, 32.0f, 0.0f, 1.0f };
    VkRect2D sc = { { 0, 0 }, { 64, 32 } };
    vkCmdSetViewport(cb, 0, 1, &vp);
    vkCmdSetScissor(cb, 0, 1, &sc);
    QDBrushPush bx = { .rect = { 2, 2, 6, 6 }, .target = { 64, 32 }, .fg = 0x00FFFFFFu };
    vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pxor);
    vkCmdPushConstants(cb, layout, pcr.stageFlags, 0, sizeof bx, &bx);
    vkCmdDraw(cb, 6, 1, 0, 0);
    QDBrushPush bp = { .rect = { 10, 0, 18, 8 }, .target = { 64, 32 }, .pattern = { 0xAAAAAAAAu, 0xAAAAAAAAu }, .fg = 0, .bg = 0x00FFFFFFu,
                       .flags = QDBRUSH_PATTERN };
    vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pcopy);
    vkCmdPushConstants(cb, layout, pcr.stageFlags, 0, sizeof bp, &bp);
    vkCmdDraw(cb, 6, 1, 0, 0);
    vkCmdEndRenderPass(cb);
    if (vkEndCommandBuffer(cb) != VK_SUCCESS || vkResetFences(dev, 1, &fence) != VK_SUCCESS) return "vkEndCommandBuffer (brush)";
    if (vkQueueSubmit(q, 1, &si, fence) != VK_SUCCESS || vkWaitForFences(dev, 1, &fence, VK_TRUE, UINT64_MAX) != VK_SUCCESS) return "submit (brush)";

    /* A compositor layer: B's red block (8..24) shown at half opacity over C's blue at (32,16)-(40,24), source-over. */
    VkShaderModuleCreateInfo cvci = { .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = kQDCompositeVert_size, .pCode = kQDCompositeVert };
    VkShaderModuleCreateInfo cfci = { .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = kQDCompositeFrag_size, .pCode = kQDCompositeFrag };
    VkShaderModule cvs = VK_NULL_HANDLE, cfs = VK_NULL_HANDLE;
    if (vkCreateShaderModule(dev, &cvci, NULL, &cvs) != VK_SUCCESS || vkCreateShaderModule(dev, &cfci, NULL, &cfs) != VK_SUCCESS) return "vkCreateShaderModule (composite)";
    VkSamplerCreateInfo smci = { .sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO, .magFilter = VK_FILTER_NEAREST, .minFilter = VK_FILTER_NEAREST,
                                 .addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, .addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
                                 .addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE };
    VkSampler smp = VK_NULL_HANDLE;
    if (vkCreateSampler(dev, &smci, NULL, &smp) != VK_SUCCESS) return "vkCreateSampler";
    VkDescriptorSetLayoutBinding dsb = { .binding = 0, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .descriptorCount = 1,
                                         .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT };
    VkDescriptorSetLayoutCreateInfo dslci = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .bindingCount = 1, .pBindings = &dsb };
    VkDescriptorSetLayout dsl = VK_NULL_HANDLE;
    if (vkCreateDescriptorSetLayout(dev, &dslci, NULL, &dsl) != VK_SUCCESS) return "vkCreateDescriptorSetLayout";
    VkDescriptorPoolSize dps = { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1 };
    VkDescriptorPoolCreateInfo dpci = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, .maxSets = 1, .poolSizeCount = 1, .pPoolSizes = &dps };
    VkDescriptorPool dpool = VK_NULL_HANDLE;
    if (vkCreateDescriptorPool(dev, &dpci, NULL, &dpool) != VK_SUCCESS) return "vkCreateDescriptorPool";
    VkDescriptorSetAllocateInfo dsai = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, .descriptorPool = dpool, .descriptorSetCount = 1,
                                         .pSetLayouts = &dsl };
    VkDescriptorSet dset = VK_NULL_HANDLE;
    if (vkAllocateDescriptorSets(dev, &dsai, &dset) != VK_SUCCESS) return "vkAllocateDescriptorSets";
    VkImageViewCreateInfo vciB = vciA;
    vciB.image = b;
    VkImageView viewB = VK_NULL_HANDLE;
    if (vkCreateImageView(dev, &vciB, NULL, &viewB) != VK_SUCCESS) return "vkCreateImageView (B)";
    VkDescriptorImageInfo dii = { .sampler = smp, .imageView = viewB, .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
    VkWriteDescriptorSet wds = { .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = dset, .dstBinding = 0, .descriptorCount = 1,
                                 .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .pImageInfo = &dii };
    vkUpdateDescriptorSets(dev, 1, &wds, 0, NULL);
    VkPushConstantRange lpcr = { VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(QDLayerPush) };
    VkPipelineLayoutCreateInfo lplci = { .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 1, .pSetLayouts = &dsl,
                                         .pushConstantRangeCount = 1, .pPushConstantRanges = &lpcr };
    VkPipelineLayout llayout = VK_NULL_HANDLE;
    if (vkCreatePipelineLayout(dev, &lplci, NULL, &llayout) != VK_SUCCESS) return "vkCreatePipelineLayout (composite)";
    stages[0].module = cvs; stages[1].module = cfs;
    VkPipelineColorBlendAttachmentState over = { .blendEnable = VK_TRUE, .srcColorBlendFactor = VK_BLEND_FACTOR_ONE,
                                                 .dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA, .colorBlendOp = VK_BLEND_OP_ADD,
                                                 .srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE, .dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
                                                 .alphaBlendOp = VK_BLEND_OP_ADD, .colorWriteMask = 0xF };
    cbs.logicOpEnable = VK_FALSE;
    cbs.pAttachments = &over;
    gp.layout = llayout;
    gp.renderPass = rp;
    VkPipeline pover = VK_NULL_HANDLE;
    if (vkCreateGraphicsPipelines(dev, VK_NULL_HANDLE, 1, &gp, NULL, &pover) != VK_SUCCESS) return "vkCreateGraphicsPipelines (composite)";
    if (vkBeginCommandBuffer(cb, &bi) != VK_SUCCESS) return "vkBeginCommandBuffer (composite)";
    vkCmdBeginRenderPass(cb, &rbi, VK_SUBPASS_CONTENTS_INLINE);
    vkCmdSetViewport(cb, 0, 1, &vp);
    vkCmdSetScissor(cb, 0, 1, &sc);
    vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pover);
    vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, llayout, 0, 1, &dset, 0, NULL);
    QDLayerPush lp = { .rect = { 32, 16, 40, 24 }, .target = { 64, 32 }, .offset = { 16, 0 }, .opacity = 0.5f, .flags = 0 };
    vkCmdPushConstants(cb, llayout, lpcr.stageFlags, 0, sizeof lp, &lp);
    vkCmdDraw(cb, 6, 1, 0, 0);
    vkCmdEndRenderPass(cb);
    if (vkEndCommandBuffer(cb) != VK_SUCCESS || vkResetFences(dev, 1, &fence) != VK_SUCCESS) return "vkEndCommandBuffer (composite)";
    if (vkQueueSubmit(q, 1, &si, fence) != VK_SUCCESS || vkWaitForFences(dev, 1, &fence, VK_TRUE, UINT64_MAX) != VK_SUCCESS) return "submit (composite)";

    VkImageSubresource sub = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0 };
    VkSubresourceLayout la, lb, lc;
    vkGetImageSubresourceLayout(dev, a, &sub, &la);
    vkGetImageSubresourceLayout(dev, b, &sub, &lb);
    vkGetImageSubresourceLayout(dev, c, &sub, &lc);
    void *pa = NULL, *pb = NULL, *pc = NULL;
    if (vkMapMemory(dev, am, 0, VK_WHOLE_SIZE, 0, &pa) != VK_SUCCESS || vkMapMemory(dev, bm, 0, VK_WHOLE_SIZE, 0, &pb) != VK_SUCCESS ||
        vkMapMemory(dev, cm, 0, VK_WHOLE_SIZE, 0, &pc) != VK_SUCCESS) return "vkMapMemory";
    static const uint8_t bgra_red[4] = { 0, 0, 255, 255 }, bgra_blue[4] = { 255, 0, 0, 255 };
    static const uint8_t rgba_red[4] = { 255, 0, 0, 255 }, rgba_blue[4] = { 0, 0, 255, 255 }, rgba_green[4] = { 0, 255, 0, 255 };
    const uint8_t *A = (const uint8_t *)pa, *B = (const uint8_t *)pb, *C = (const uint8_t *)pc;
    static const uint8_t red_xor_white[4] = { 0xFF, 0xFF, 0x00, 0xFF }, black0[4] = { 0, 0, 0, 0 }, white0[4] = { 0xFF, 0xFF, 0xFF, 0 };
    static const uint8_t half_red_over_blue[4] = { 128, 0, 128, 255 };   /* 0.5 red + (1 - 0.5) blue, alpha 0.5 + 0.5 */
    const char *bad = NULL;
    if (!px_is(B, lb.rowPitch, 0, 0, bgra_blue)) bad = "clear";
    else if (!px_is(B, lb.rowPitch, 8, 8, bgra_red) || !px_is(B, lb.rowPitch, 23, 23, bgra_red) || !px_is(B, lb.rowPitch, 24, 24, bgra_blue)) bad = "copy";
    else if (!px_is(B, lb.rowPitch, 44, 4, bgra_red) || !px_is(B, lb.rowPitch, 48, 4, bgra_blue)) bad = "blit";
    else if (!px_is(C, lc.rowPitch, 1, 1, rgba_red) || !px_is(C, lc.rowPitch, 5, 5, rgba_blue)) bad = "format-converting blit";
    else if (!px_is(C, lc.rowPitch, 9, 9, rgba_green) || !px_is(C, lc.rowPitch, 12, 12, rgba_blue)) bad = "render pass clear";
    else if (!px_is(A, la.rowPitch, 2, 2, red_xor_white) || !px_is(A, la.rowPitch, 5, 5, red_xor_white) || !px_is(A, la.rowPitch, 6, 6, bgra_red) ||
             !px_is(A, la.rowPitch, 1, 3, bgra_red) || !px_is(A, la.rowPitch, 3, 4, red_xor_white)) bad = "XOR brush draw";
    else if (!px_is(A, la.rowPitch, 10, 1, black0) || !px_is(A, la.rowPitch, 11, 1, white0) || !px_is(A, la.rowPitch, 17, 7, white0) ||
             !px_is(A, la.rowPitch, 18, 1, bgra_red)) bad = "patterned brush draw";
    else if (!px_is(C, lc.rowPitch, 32, 16, half_red_over_blue) || !px_is(C, lc.rowPitch, 39, 23, half_red_over_blue) ||
             !px_is(C, lc.rowPitch, 40, 20, rgba_blue) || !px_is(C, lc.rowPitch, 31, 20, rgba_blue)) bad = "compositor layer (blend)";
    vkUnmapMemory(dev, am);
    vkUnmapMemory(dev, bm);
    vkUnmapMemory(dev, cm);

    if (vkResetFences(dev, 1, &fence) != VK_SUCCESS || vkGetFenceStatus(dev, fence) != VK_NOT_READY) bad = bad ? bad : "vkResetFences";
    if (vkResetCommandBuffer(cb, 0) != VK_SUCCESS) bad = bad ? bad : "vkResetCommandBuffer";
    vkDestroyPipeline(dev, pover, NULL);
    vkDestroyPipelineLayout(dev, llayout, NULL);
    vkDestroyImageView(dev, viewB, NULL);
    vkDestroyDescriptorPool(dev, dpool, NULL);
    vkDestroyDescriptorSetLayout(dev, dsl, NULL);
    vkDestroySampler(dev, smp, NULL);
    vkDestroyShaderModule(dev, cvs, NULL);
    vkDestroyShaderModule(dev, cfs, NULL);
    vkDestroyPipeline(dev, pxor, NULL);
    vkDestroyPipeline(dev, pcopy, NULL);
    vkDestroyPipelineLayout(dev, layout, NULL);
    vkDestroyShaderModule(dev, vsm, NULL);
    vkDestroyShaderModule(dev, fsm, NULL);
    vkDestroyFramebuffer(dev, fbA, NULL);
    vkDestroyImageView(dev, viewA, NULL);
    vkDestroyRenderPass(dev, rpA, NULL);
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
    char detail[96] = "", line[256];
    const char *failed = run(detail, sizeof detail);
    if (failed) snprintf(line, sizeof line, "[VK] self-test FAILED at: %s\n", failed);
    else snprintf(line, sizeof line, "[VK] self-test passed (%s): clear, copy, scaled blit, format-converting blit, render-pass clear, XOR and pattern brush pipelines, blended compositor layer\n", detail);
    serial_puts(line);                                                  /* serial_printf drops tags it does not know */
}

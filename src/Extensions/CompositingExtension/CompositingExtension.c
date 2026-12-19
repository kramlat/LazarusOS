/*
 * CompositingExtension.c - the Compositing Extension ('INIT', creator 'CMGR')
 *
 * A code fragment in System Folder:Extensions, loaded by the kernel at startup (not with extensions off) and started at InitMain. It
 * puts layers - a window's pixels, and anything else made of 32-bit pixels - onto a destination within damage rectangles: an opaque layer
 * at full opacity is a copy; anything else is blended source-over (premultiplied alpha, times the layer's opacity) by the layer shader
 * on QuickDraw's own Vulkan device, or on the CPU with the same arithmetic in the same order, so the bytes are the same either way.
 *
 * Imports: the Vulkan entry points (VulkanLib), the device and images QuickDraw lends it (QuickDrawVulkanLib), memcpy/memset
 * (InterfaceLib). Everything it makes it keeps for the life of the system.
 */
#include "QuickDraw/QDCompositor.h"
#include "QuickDraw/QDBrush.h"
#include "gen/qd_composite_spv.h"
#include <string.h>

#define MAX_RECTS 256

static QDVKDeviceInfo g_dev;
static bool g_vulkan;                           /* the pipeline below exists: layers are blended on Vulkan */
static VkCommandPool g_pool;
static VkCommandBuffer g_cb;
static VkFence g_fence;
static VkShaderModule g_vs, g_fs;
static VkSampler g_sampler;
static VkDescriptorSetLayout g_dsl;             /* one combined image sampler: the layer */
static VkDescriptorPool g_dpool;
static VkPipelineLayout g_layout;
static VkPipeline g_over;                       /* source-over, premultiplied */

static bool make_pipeline(void) {
    VkCommandPoolCreateInfo pci = { .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT,
                                    .queueFamilyIndex = g_dev.queueFamily };
    if (vkCreateCommandPool(g_dev.device, &pci, NULL, &g_pool) != VK_SUCCESS) return false;
    VkCommandBufferAllocateInfo cai = { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, .commandPool = g_pool,
                                        .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY, .commandBufferCount = 1 };
    VkFenceCreateInfo fci = { .sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO };
    if (vkAllocateCommandBuffers(g_dev.device, &cai, &g_cb) != VK_SUCCESS || vkCreateFence(g_dev.device, &fci, NULL, &g_fence) != VK_SUCCESS)
        return false;

    VkShaderModuleCreateInfo vci = { .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = kQDCompositeVert_size, .pCode = kQDCompositeVert };
    VkShaderModuleCreateInfo fsi = { .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = kQDCompositeFrag_size, .pCode = kQDCompositeFrag };
    VkSamplerCreateInfo smci = { .sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO, .magFilter = VK_FILTER_NEAREST, .minFilter = VK_FILTER_NEAREST,
                                 .addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, .addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
                                 .addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE };
    VkDescriptorSetLayoutBinding dsb = { .binding = 0, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .descriptorCount = 1,
                                         .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT };
    VkDescriptorSetLayoutCreateInfo dslci = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .bindingCount = 1, .pBindings = &dsb };
    VkDescriptorPoolSize dps = { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 4 };
    VkDescriptorPoolCreateInfo dpci = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, .flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT,
                                        .maxSets = 4, .poolSizeCount = 1, .pPoolSizes = &dps };
    if (vkCreateShaderModule(g_dev.device, &vci, NULL, &g_vs) != VK_SUCCESS || vkCreateShaderModule(g_dev.device, &fsi, NULL, &g_fs) != VK_SUCCESS ||
        vkCreateSampler(g_dev.device, &smci, NULL, &g_sampler) != VK_SUCCESS ||
        vkCreateDescriptorSetLayout(g_dev.device, &dslci, NULL, &g_dsl) != VK_SUCCESS ||
        vkCreateDescriptorPool(g_dev.device, &dpci, NULL, &g_dpool) != VK_SUCCESS) return false;
    VkPushConstantRange pcr = { VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(QDLayerPush) };
    VkPipelineLayoutCreateInfo plci = { .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 1, .pSetLayouts = &g_dsl,
                                        .pushConstantRangeCount = 1, .pPushConstantRanges = &pcr };
    if (vkCreatePipelineLayout(g_dev.device, &plci, NULL, &g_layout) != VK_SUCCESS) return false;

    VkPipelineShaderStageCreateInfo stages[2] = {
        { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_VERTEX_BIT, .module = g_vs, .pName = "main" },
        { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_FRAGMENT_BIT, .module = g_fs, .pName = "main" } };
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
                                        .pMultisampleState = &ms, .pColorBlendState = &cbs, .pDynamicState = &ds, .layout = g_layout,
                                        .renderPass = g_dev.renderPass };
    return vkCreateGraphicsPipelines(g_dev.device, VK_NULL_HANDLE, 1, &gp, NULL, &g_over) == VK_SUCCESS;
}

/* The CPU's compositing: the same arithmetic as the layer shader and the source-over blend (composite.frag, vk_core.c), in the same
 * order, so either way gives the same bytes. Opaque layers are copies. */
static void composite_cpu(uint8_t *dst, uint32_t dst_pitch, const QDVKLayer *layer, const QDVKRect *r, uint32_t n) {
    bool copy = layer->opacity == 255 && !layer->alpha;
    float op = (float)layer->opacity / 255.0f;
    for (uint32_t i = 0; i < n; i++) {
        for (int32_t y = r[i].top; y < r[i].bottom; y++) {
            const uint8_t *s = (const uint8_t *)layer->pixels + (size_t)(y - layer->v) * (UInt16)layer->rowBytes + (size_t)(r[i].left - layer->h) * 4u;
            uint8_t *d = dst + (size_t)y * dst_pitch + (size_t)r[i].left * 4u;
            if (copy) { memcpy(d, s, (size_t)(r[i].right - r[i].left) * 4u); continue; }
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

static bool submit(void) {
    if (vkEndCommandBuffer(g_cb) != VK_SUCCESS || vkResetFences(g_dev.device, 1, &g_fence) != VK_SUCCESS) return false;
    VkSubmitInfo si = { .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &g_cb };
    if (vkQueueSubmit(g_dev.queue, 1, &si, g_fence) != VK_SUCCESS) return false;
    return vkWaitForFences(g_dev.device, 1, &g_fence, VK_TRUE, UINT64_MAX) == VK_SUCCESS;
}

/* On Vulkan: both sides in QuickDraw's images (different ones), every rectangle inside both. */
static bool composite_vulkan(Ptr dstBase, SInt16 dstRowBytes, const QDVKLayer *layer, const QDVKRect *cut, uint32_t n) {
    QDVKImageInfo d, s;
    if (!g_vulkan || !QDVK_GetImage(dstBase, dstRowBytes, &d) || !QDVK_GetImage(layer->pixels, layer->rowBytes, &s) || d.image == s.image) return false;
    for (uint32_t i = 0; i < n; i++)
        if (d.x0 + cut[i].right > (int32_t)d.width || d.y0 + cut[i].bottom > (int32_t)d.height ||
            s.x0 + cut[i].right - layer->h > (int32_t)s.width || s.y0 + cut[i].bottom - layer->v > (int32_t)s.height) return false;
    bool copy = layer->opacity == 255 && !layer->alpha;
    VkDescriptorSet set = VK_NULL_HANDLE;
    if (!copy) {
        VkDescriptorSetAllocateInfo ai = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, .descriptorPool = g_dpool, .descriptorSetCount = 1,
                                           .pSetLayouts = &g_dsl };
        if (vkAllocateDescriptorSets(g_dev.device, &ai, &set) != VK_SUCCESS) return false;
        VkDescriptorImageInfo ii = { .sampler = g_sampler, .imageView = s.view, .imageLayout = VK_IMAGE_LAYOUT_GENERAL };
        VkWriteDescriptorSet wr = { .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = set, .dstBinding = 0, .descriptorCount = 1,
                                    .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .pImageInfo = &ii };
        vkUpdateDescriptorSets(g_dev.device, 1, &wr, 0, NULL);
    }
    VkCommandBufferBeginInfo bi = { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT };
    bool ok = vkBeginCommandBuffer(g_cb, &bi) == VK_SUCCESS;
    if (ok && copy) {
        VkImageSubresourceLayers sub = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
        static VkImageCopy cp[MAX_RECTS];                              /* static: kept off the stack (one composite runs at a time) */
        for (uint32_t i = 0; i < n; i++)
            cp[i] = (VkImageCopy){ .srcSubresource = sub, .srcOffset = { s.x0 + cut[i].left - layer->h, s.y0 + cut[i].top - layer->v, 0 },
                                   .dstSubresource = sub, .dstOffset = { d.x0 + cut[i].left, d.y0 + cut[i].top, 0 },
                                   .extent = { (uint32_t)(cut[i].right - cut[i].left), (uint32_t)(cut[i].bottom - cut[i].top), 1 } };
        vkCmdCopyImage(g_cb, s.image, VK_IMAGE_LAYOUT_GENERAL, d.image, VK_IMAGE_LAYOUT_GENERAL, n, cp);
    } else if (ok) {
        VkRenderPassBeginInfo rbi = { .sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, .renderPass = g_dev.renderPass, .framebuffer = d.framebuffer,
                                      .renderArea = { { 0, 0 }, { d.width, d.height } } };
        vkCmdBeginRenderPass(g_cb, &rbi, VK_SUBPASS_CONTENTS_INLINE);
        VkViewport vp = { 0.0f, 0.0f, (float)d.width, (float)d.height, 0.0f, 1.0f };
        vkCmdSetViewport(g_cb, 0, 1, &vp);
        vkCmdBindPipeline(g_cb, VK_PIPELINE_BIND_POINT_GRAPHICS, g_over);
        vkCmdBindDescriptorSets(g_cb, VK_PIPELINE_BIND_POINT_GRAPHICS, g_layout, 0, 1, &set, 0, NULL);
        QDLayerPush pc = { .target = { (int32_t)d.width, (int32_t)d.height }, .offset = { d.x0 + layer->h - s.x0, d.y0 + layer->v - s.y0 },
                           .opacity = (float)layer->opacity / 255.0f, .flags = layer->alpha ? QDLAYER_ALPHA : 0u };
        for (uint32_t i = 0; i < n; i++) {
            pc.rect[0] = d.x0 + cut[i].left; pc.rect[1] = d.y0 + cut[i].top; pc.rect[2] = d.x0 + cut[i].right; pc.rect[3] = d.y0 + cut[i].bottom;
            VkRect2D sc = { { pc.rect[0], pc.rect[1] }, { (uint32_t)(pc.rect[2] - pc.rect[0]), (uint32_t)(pc.rect[3] - pc.rect[1]) } };
            vkCmdSetScissor(g_cb, 0, 1, &sc);                           /* the damage, exactly */
            vkCmdPushConstants(g_cb, g_layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof pc, &pc);
            vkCmdDraw(g_cb, 6, 1, 0, 0);
        }
        vkCmdEndRenderPass(g_cb);
    }
    ok = ok && submit();
    if (set) vkFreeDescriptorSets(g_dev.device, g_dpool, 1, &set);
    if (!ok) return false;
    static bool told_copy, told_blend;
    if (copy && !told_copy) { told_copy = true; QDVK_Log("[VK] Compositing Extension: first opaque layer composited on Vulkan (damage rects, vkCmdCopyImage)\n"); }
    if (!copy && !told_blend) { told_blend = true; QDVK_Log("[VK] Compositing Extension: first translucent layer composited on Vulkan (layer shader, source-over)\n"); }
    return true;
}

static QDVKCompositeResult composite(Ptr dstBase, SInt16 dstRowBytes, const QDVKLayer *layer, const QDVKRect *rects, UInt32 n, Boolean cpuOnly) {
    if (!dstBase || !layer || !rects || n > MAX_RECTS) return kQDVKCompositeFailed;
    if (!cpuOnly && composite_vulkan(dstBase, dstRowBytes, layer, rects, n)) return kQDVKCompositeVulkan;
    composite_cpu((uint8_t *)dstBase, (UInt16)dstRowBytes, layer, rects, n);
    return kQDVKCompositeCPU;
}

static const QDVKCompositor kCompositor = { kQDVKCompositorVersion, "Compositing Extension", composite };

/* The entry the kernel calls once the fragment is loaded. Without Vulkan the extension still composites, on the CPU. */
OSErr InitMain(void);
OSErr InitMain(void) {
    g_vulkan = QDVK_GetDeviceInfo(&g_dev) && make_pipeline();
    QDVK_Log(g_vulkan ? "[VK] Compositing Extension: layer pipeline ready on QuickDraw's Vulkan device\n"
                      : "[VK] Compositing Extension: no Vulkan pipeline; layers are blended on the CPU\n");
    return QDVK_InstallCompositor(&kCompositor) ? noErr : paramErr;
}

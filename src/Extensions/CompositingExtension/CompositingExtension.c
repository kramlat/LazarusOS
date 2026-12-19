/*
 * CompositingExtension.c - the Compositing Extension ('INIT', creator 'CMGR')
 *
 * A code fragment in System Folder:Extensions, loaded by the kernel at startup (not with extensions off) and started at InitMain. It
 * puts layers - a window's pixels, and anything else made of 32-bit pixels - onto a destination within damage rectangles: an opaque layer
 * at full opacity is a copy; anything else is blended source-over (premultiplied alpha, times the layer's opacity) by the layer shader
 * on QuickDraw's own Vulkan device, or on the CPU with the same arithmetic in the same order, so the bytes are the same either way.
 *
 * It also presents the screen: the desktop surface QuickDraw draws into is copied to the display, and the outlines (the Finder's drag
 * ghosts and selection band, the launch zoom) are drawn over the display copy as translucent overlays - never into the surface, so an
 * outline taken away leaves nothing behind, whatever was drawn under it meanwhile.
 *
 * Imports: the Vulkan entry points (VulkanLib), the device and images QuickDraw lends it (QuickDrawVulkanLib), memcpy/memset
 * (InterfaceLib). Everything it makes it keeps for the life of the system.
 */
#include "QuickDraw/QDCompositor.h"
#include "QuickDraw/QDBrush.h"
#include "gen/qd_composite_spv.h"
#include "gen/cmgr_overlay_spv.h"
#include "Appearance/Appearance.h"
#include <string.h>

#define MAX_RECTS 256

static QDVKDeviceInfo g_dev;
static bool g_vulkan;                           /* the pipelines below exist: layers and overlays are drawn on Vulkan */
static VkCommandPool g_pool;
static VkCommandBuffer g_cb;
static VkFence g_fence;
static VkShaderModule g_vs, g_fs, g_ovs, g_ofs;
static VkSampler g_sampler;
static VkDescriptorSetLayout g_dsl;             /* one combined image sampler: the layer */
static VkDescriptorPool g_dpool;
static VkPipelineLayout g_layout, g_olayout;
static VkPipeline g_over;                       /* layers: source-over, premultiplied */
static VkPipeline g_overlay;                    /* overlays: a solid premultiplied colour, source-over */

/* The overlays' push constants (overlay.glsl). */
typedef struct { int32_t rect[4]; int32_t target[2]; int32_t reserved[2]; float color[4]; } OverlayPush;
static_assert(sizeof(OverlayPush) == 48, "OverlayPush must match overlay.glsl's push block");

/* A pipeline that draws a rectangle (two triangles from the vertex index) blended source-over with premultiplied alpha into an image of
 * QuickDraw's render pass, viewport and scissor set per draw. */
static bool blend_pipeline(VkShaderModule vs, VkShaderModule fs, VkPipelineLayout layout, VkPipeline *out) {
    VkPipelineShaderStageCreateInfo stages[2] = {
        { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_VERTEX_BIT, .module = vs, .pName = "main" },
        { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_FRAGMENT_BIT, .module = fs, .pName = "main" } };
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
                                        .pMultisampleState = &ms, .pColorBlendState = &cbs, .pDynamicState = &ds, .layout = layout,
                                        .renderPass = g_dev.renderPass };
    return vkCreateGraphicsPipelines(g_dev.device, VK_NULL_HANDLE, 1, &gp, NULL, out) == VK_SUCCESS;
}

static bool make_pipelines(void) {
    VkCommandPoolCreateInfo pci = { .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT,
                                    .queueFamilyIndex = g_dev.queueFamily };
    if (vkCreateCommandPool(g_dev.device, &pci, NULL, &g_pool) != VK_SUCCESS) return false;
    VkCommandBufferAllocateInfo cai = { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, .commandPool = g_pool,
                                        .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY, .commandBufferCount = 1 };
    VkFenceCreateInfo fci = { .sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO };
    if (vkAllocateCommandBuffers(g_dev.device, &cai, &g_cb) != VK_SUCCESS || vkCreateFence(g_dev.device, &fci, NULL, &g_fence) != VK_SUCCESS)
        return false;

    /* layers: the composite shaders, the layer through a sampler */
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
    if (vkCreatePipelineLayout(g_dev.device, &plci, NULL, &g_layout) != VK_SUCCESS || !blend_pipeline(g_vs, g_fs, g_layout, &g_over)) return false;

    /* overlays: the overlay shaders, a colour in push constants */
    VkShaderModuleCreateInfo ovci = { .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = kCMGROverlayVert_size, .pCode = kCMGROverlayVert };
    VkShaderModuleCreateInfo ofci = { .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = kCMGROverlayFrag_size, .pCode = kCMGROverlayFrag };
    VkPushConstantRange opcr = { VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(OverlayPush) };
    VkPipelineLayoutCreateInfo oplci = { .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .pushConstantRangeCount = 1, .pPushConstantRanges = &opcr };
    return vkCreateShaderModule(g_dev.device, &ovci, NULL, &g_ovs) == VK_SUCCESS && vkCreateShaderModule(g_dev.device, &ofci, NULL, &g_ofs) == VK_SUCCESS &&
           vkCreatePipelineLayout(g_dev.device, &oplci, NULL, &g_olayout) == VK_SUCCESS && blend_pipeline(g_ovs, g_ofs, g_olayout, &g_overlay);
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

/* ---- outlines ----------------------------------------------------------------------------------------------------------------------
 * The outlines over the screen, in the order they were shown. Callers toggle them, as they drew and redrew XOR frames. */
#define MAX_OUTLINES 128
static Rect g_outlines[MAX_OUTLINES];
static int g_noutlines;

static Boolean toggle_outline(const Rect *r) {
    if (!r) return false;
    for (int i = 0; i < g_noutlines; i++) {
        const Rect *o = &g_outlines[i];
        if (o->top != r->top || o->left != r->left || o->bottom != r->bottom || o->right != r->right) continue;
        for (int k = i + 1; k < g_noutlines; k++) g_outlines[k - 1] = g_outlines[k];
        g_noutlines--;
        return true;
    }
    AppearanceCompositing look;                                         /* the Appearance Manager's choice: translucent, or the classic XOR */
    Appearance_GetCompositing(&look);
    if (!look.translucentOutlines) return false;                       /* an outline shown already still goes away above */
    if (g_noutlines >= MAX_OUTLINES) return false;
    g_outlines[g_noutlines++] = *r;
    return true;
}

/* An outline's look: a 1-pixel dark edge outside a 2-pixel light band, both translucent, over a faint light fill - light on dark and dark
 * on light, so it reads over the desktop and over a white window alike. Premultiplied, in memory order (B, G, R, A). */
static const uint8_t kEdge[4] = { 0, 0, 0, 140 };              /* black, 55% */
static const uint8_t kBand[4] = { 210, 210, 210, 210 };        /* white, 82% */
static const uint8_t kFill[4] = { 40, 40, 40, 40 };            /* white, 16% */

typedef struct { QDVKRect r; const uint8_t *c; } Paint;          /* one rectangle of one colour, in display pixels */
#define MAX_PAINTS 4096                                        /* the outlines' and the shadows' together */

static void add_paint(Paint *out, uint32_t *n, int32_t l, int32_t t, int32_t r, int32_t b, int32_t w, int32_t h, const uint8_t *c) {
    if (l < 0) l = 0;
    if (t < 0) t = 0;
    if (r > w) r = w;
    if (b > h) b = h;
    if (r > l && b > t && *n < MAX_PAINTS) out[(*n)++] = (Paint){ { l, t, r, b }, c };
}

/* The part of `o` between `a` and `b` pixels in from its edge (all of it, inset by a, when nothing is left inside): disjoint pieces. */
static void add_ring(Paint *out, uint32_t *n, const Rect *o, int32_t a, int32_t b, int32_t w, int32_t h, const uint8_t *c) {
    int32_t L = o->left + a, T = o->top + a, R = o->right - a, B = o->bottom - a;
    if (R <= L || B <= T) return;
    int32_t l = o->left + b, t = o->top + b, r = o->right - b, bt = o->bottom - b;
    if (r <= l || bt <= t) { add_paint(out, n, L, T, R, B, w, h, c); return; }
    add_paint(out, n, L, T, R, t, w, h, c);                     /* top */
    add_paint(out, n, L, bt, R, B, w, h, c);                    /* bottom */
    add_paint(out, n, L, t, l, bt, w, h, c);                    /* left */
    add_paint(out, n, r, t, R, bt, w, h, c);                    /* right */
}

static uint32_t outline_paints(int32_t w, int32_t h, Paint *out, uint32_t n) {
    for (int i = 0; i < g_noutlines; i++) {
        const Rect *o = &g_outlines[i];
        add_ring(out, &n, o, 0, 1, w, h, kEdge);
        add_ring(out, &n, o, 1, 3, w, h, kBand);
        add_paint(out, &n, o->left + 3, o->top + 3, o->right - 3, o->bottom - 3, w, h, kFill);
    }
    return n;
}

/* ---- window shadows ----------------------------------------------------------------------------------------------------------------
 * The windows as the Window Manager last described them (QDVK_SetScene): their frames, front to back, and what is drawn over windows
 * in the screen itself. A window's shadow is its frame moved kShadowDX right and kShadowDY down, darkest there and fading out over
 * kShadowBlur pixels - premultiplied black in rings, the alpha falling with the square of the distance. It is drawn only where it
 * falls on what is behind the window: never on the window itself, a window in front of it, or what covers windows (open menus, the
 * menu bar, the control strip). Drawn at present, over the display copy, so it follows whatever is under it and never builds up. */
#define MAX_FRAMES 32
#define MAX_COVERS 16
#define kShadowDX 2
#define kShadowDY 3
#define kShadowBlur 6
#define kShadowAlpha 84                                         /* the darkest: 33% */
static Rect g_frames[MAX_FRAMES];
static UInt32 g_nframes;
static Rect g_covers[MAX_COVERS];
static UInt32 g_ncovers;
static uint8_t g_shadow[kShadowBlur + 1][4];                    /* ring d pixels out from the moved frame (0: the frame itself) */

#define MAX_MENUS 16
static QDVKMenuLayer g_menus[MAX_MENUS];                          /* the top layer: the menu bar and the open menus (see below) */
static UInt32 g_nmenus;
static void set_scene(const Rect *frames, UInt32 frameCount, const QDVKMenuLayer *menus, UInt32 menuCount, const Rect *covers, UInt32 coverCount) {
    g_nmenus = 0;
    for (UInt32 i = 0; menus && i < menuCount && g_nmenus < MAX_MENUS; i++) g_menus[g_nmenus++] = menus[i];
    g_nframes = 0;
    for (UInt32 i = 0; frames && i < frameCount && g_nframes < MAX_FRAMES; i++) g_frames[g_nframes++] = frames[i];
    g_ncovers = 0;
    for (UInt32 i = 0; covers && i < coverCount && g_ncovers < MAX_COVERS; i++) g_covers[g_ncovers++] = covers[i];
}

static void make_shadow_rings(void) {
    for (int d = 0; d <= kShadowBlur; d++) {
        int f = kShadowBlur + 1 - d;                            /* (blur + 1 - d) / (blur + 1), squared */
        g_shadow[d][3] = (uint8_t)(kShadowAlpha * f * f / ((kShadowBlur + 1) * (kShadowBlur + 1)));
    }
}

/* `r` less every rectangle of `cuts` from index k on, as paints of colour c: the first cut that meets it splits it into up to four
 * pieces around the cut, each taken on to the next cut. */
static void add_uncovered(Paint *out, uint32_t *n, QDVKRect r, const Rect *cuts, UInt32 ncuts, UInt32 k, int32_t w, int32_t h,
                          const uint8_t *c) {
    for (; k < ncuts; k++) {
        const Rect *x = &cuts[k];
        if (x->left >= r.right || x->right <= r.left || x->top >= r.bottom || x->bottom <= r.top) continue;
        int32_t t = x->top > r.top ? x->top : r.top, b = x->bottom < r.bottom ? x->bottom : r.bottom;
        if (r.top < t) add_uncovered(out, n, (QDVKRect){ r.left, r.top, r.right, t }, cuts, ncuts, k + 1, w, h, c);
        if (b < r.bottom) add_uncovered(out, n, (QDVKRect){ r.left, b, r.right, r.bottom }, cuts, ncuts, k + 1, w, h, c);
        if (r.left < x->left) add_uncovered(out, n, (QDVKRect){ r.left, t, x->left, b }, cuts, ncuts, k + 1, w, h, c);
        if (x->right < r.right) add_uncovered(out, n, (QDVKRect){ x->right, t, r.right, b }, cuts, ncuts, k + 1, w, h, c);
        return;
    }
    add_paint(out, n, r.left, r.top, r.right, r.bottom, w, h, c);
}

static uint32_t shadow_paints(int32_t w, int32_t h, Paint *out) {
    uint32_t n = 0;
    static Rect cuts[MAX_FRAMES + MAX_COVERS];
    for (UInt32 i = 0; i < g_nframes; i++) {
        UInt32 nc = 0;
        for (UInt32 j = 0; j <= i; j++) cuts[nc++] = g_frames[j];      /* the window itself and those in front of it */
        for (UInt32 j = 0; j < g_ncovers; j++) cuts[nc++] = g_covers[j];
        const Rect *f = &g_frames[i];
        int32_t L = f->left + kShadowDX, T = f->top + kShadowDY, R = f->right + kShadowDX, B = f->bottom + kShadowDY;
        add_uncovered(out, &n, (QDVKRect){ L, T, R, B }, cuts, nc, 0, w, h, g_shadow[0]);
        for (int32_t d = 1; d <= kShadowBlur; d++) {                    /* the ring d pixels out: four bands */
            add_uncovered(out, &n, (QDVKRect){ L - d, T - d, R + d, T - d + 1 }, cuts, nc, 0, w, h, g_shadow[d]);
            add_uncovered(out, &n, (QDVKRect){ L - d, B + d - 1, R + d, B + d }, cuts, nc, 0, w, h, g_shadow[d]);
            add_uncovered(out, &n, (QDVKRect){ L - d, T - d + 1, L - d + 1, B + d - 1 }, cuts, nc, 0, w, h, g_shadow[d]);
            add_uncovered(out, &n, (QDVKRect){ R + d - 1, T - d + 1, R + d, B + d - 1 }, cuts, nc, 0, w, h, g_shadow[d]);
        }
    }
    return n;
}

/* A colour over the display on the CPU: the overlay shader and the source-over blend's arithmetic (overlay.frag, vk_core.c). */
static void paint_cpu(uint8_t *dst, uint32_t pitch, const Paint *p, uint32_t n) {
    for (uint32_t i = 0; i < n; i++) {
        float c[4];
        for (int k = 0; k < 4; k++) c[k] = (float)p[i].c[k] / 255.0f;
        for (int32_t y = p[i].r.top; y < p[i].r.bottom; y++) {
            uint8_t *d = dst + (size_t)y * pitch + (size_t)p[i].r.left * 4u;
            for (int32_t x = p[i].r.left; x < p[i].r.right; x++, d += 4)
                for (int k = 0; k < 4; k++) {
                    float v = c[k] * 1.0f + ((float)d[k] / 255.0f) * (1.0f - c[3]);
                    d[k] = !(v > 0.0f) ? 0 : (v >= 1.0f ? 255 : (uint8_t)(v * 255.0f + 0.5f));
                }
        }
    }
}

/* ---- presenting ---------------------------------------------------------------------------------------------------------------------
 * The display as a Vulkan image: QuickDraw's own when it is one of its images, else imported here over its memory (a scanout or the
 * firmware framebuffer), kept while the display stays where it is. */
typedef struct { uint8_t *base; uint32_t pitch, height; VkImage img; VkDeviceMemory mem; VkImageView view; VkFramebuffer fb; } Display;
static Display g_disps[2];                                       /* two: the display flips between a front and a back buffer */
static unsigned g_dispNext;

static void release_display(Display *d) {
    if (d->fb) vkDestroyFramebuffer(g_dev.device, d->fb, NULL);
    if (d->view) vkDestroyImageView(g_dev.device, d->view, NULL);
    if (d->img) vkDestroyImage(g_dev.device, d->img, NULL);
    if (d->mem) vkFreeMemory(g_dev.device, d->mem, NULL);
    memset(d, 0, sizeof *d);
}

static bool display_image(Ptr base, uint32_t pitch, uint32_t height, QDVKImageInfo *out) {
    if (pitch <= 0x3FFF && QDVK_GetImage(base, (SInt16)pitch, out)) return true;
    Display *d = NULL;
    for (unsigned i = 0; i < 2 && !d; i++)
        if (g_disps[i].img && g_disps[i].base == (uint8_t *)base && g_disps[i].pitch == pitch && g_disps[i].height == height) d = &g_disps[i];
    if (!d) {
        d = &g_disps[g_dispNext++ % 2];
        release_display(d);
        if (!pitch || (pitch & 3u)) return false;
        VkImageCreateInfo ci = { .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = VK_IMAGE_TYPE_2D, .format = VK_FORMAT_B8G8R8A8_UNORM,
                                 .extent = { pitch / 4u, height, 1 }, .mipLevels = 1, .arrayLayers = 1, .samples = VK_SAMPLE_COUNT_1_BIT,
                                 .tiling = VK_IMAGE_TILING_LINEAR, .usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT,
                                 .sharingMode = VK_SHARING_MODE_EXCLUSIVE, .initialLayout = VK_IMAGE_LAYOUT_PREINITIALIZED };
        if (vkCreateImage(g_dev.device, &ci, NULL, &d->img) != VK_SUCCESS) { d->img = VK_NULL_HANDLE; return false; }
        VkMemoryRequirements req;
        vkGetImageMemoryRequirements(g_dev.device, d->img, &req);
        VkImportMemoryHostPointerInfoEXT imp = { .sType = VK_STRUCTURE_TYPE_IMPORT_MEMORY_HOST_POINTER_INFO_EXT,
                                                 .handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_HOST_ALLOCATION_BIT_EXT, .pHostPointer = base };
        VkMemoryAllocateInfo ai = { .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .pNext = &imp,
                                    .allocationSize = (VkDeviceSize)pitch * height, .memoryTypeIndex = 0 };
        VkImageSubresource sub = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0 };
        VkSubresourceLayout lay;
        bool ok = req.size <= (VkDeviceSize)pitch * height && vkAllocateMemory(g_dev.device, &ai, NULL, &d->mem) == VK_SUCCESS &&
                  vkBindImageMemory(g_dev.device, d->img, d->mem, 0) == VK_SUCCESS;
        if (ok) { vkGetImageSubresourceLayout(g_dev.device, d->img, &sub, &lay); ok = lay.offset == 0 && lay.rowPitch == pitch; }
        VkImageViewCreateInfo vci = { .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = d->img, .viewType = VK_IMAGE_VIEW_TYPE_2D,
                                      .format = VK_FORMAT_B8G8R8A8_UNORM, .subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 } };
        ok = ok && vkCreateImageView(g_dev.device, &vci, NULL, &d->view) == VK_SUCCESS;
        VkFramebufferCreateInfo fci = { .sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO, .renderPass = g_dev.renderPass, .attachmentCount = 1,
                                        .pAttachments = &d->view, .width = pitch / 4u, .height = height, .layers = 1 };
        ok = ok && vkCreateFramebuffer(g_dev.device, &fci, NULL, &d->fb) == VK_SUCCESS;
        if (!ok) { release_display(d); return false; }
        d->base = (uint8_t *)base; d->pitch = pitch; d->height = height;
    }
    *out = (QDVKImageInfo){ d->img, d->view, d->fb, pitch / 4u, height, 0, 0 };
    return true;
}

/* The surface copied to the display (vkCmdCopyImage). */
static bool copy_vulkan(const QDVKPresent *p) {
    QDVKImageInfo s, d;
    if (!g_vulkan || p->surfacePitch > 0x3FFF || !QDVK_GetImage(p->surface, (SInt16)p->surfacePitch, &s) ||
        !display_image(p->display, p->displayPitch, p->height, &d) || s.image == d.image) return false;
    if (s.x0 + (int32_t)p->width > (int32_t)s.width || s.y0 + (int32_t)p->height > (int32_t)s.height ||
        d.x0 + (int32_t)p->width > (int32_t)d.width || d.y0 + (int32_t)p->height > (int32_t)d.height) return false;
    VkCommandBufferBeginInfo bi = { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT };
    if (vkBeginCommandBuffer(g_cb, &bi) != VK_SUCCESS) return false;
    VkImageSubresourceLayers sub = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
    VkImageCopy cp = { .srcSubresource = sub, .srcOffset = { s.x0, s.y0, 0 }, .dstSubresource = sub, .dstOffset = { d.x0, d.y0, 0 },
                       .extent = { p->width, p->height, 1 } };
    vkCmdCopyImage(g_cb, s.image, VK_IMAGE_LAYOUT_GENERAL, d.image, VK_IMAGE_LAYOUT_GENERAL, 1, &cp);
    return submit();
}

/* Paints over the display by the overlay shader. */
static bool paints_vulkan(const QDVKPresent *p, const Paint *paints, uint32_t n) {
    QDVKImageInfo d;
    if (!n) return true;
    if (!g_vulkan || !display_image(p->display, p->displayPitch, p->height, &d)) return false;
    VkCommandBufferBeginInfo bi = { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT };
    if (vkBeginCommandBuffer(g_cb, &bi) != VK_SUCCESS) return false;
    VkRenderPassBeginInfo rbi = { .sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, .renderPass = g_dev.renderPass, .framebuffer = d.framebuffer,
                                  .renderArea = { { 0, 0 }, { d.width, d.height } } };
    vkCmdBeginRenderPass(g_cb, &rbi, VK_SUBPASS_CONTENTS_INLINE);
    VkViewport vp = { 0.0f, 0.0f, (float)d.width, (float)d.height, 0.0f, 1.0f };
    vkCmdSetViewport(g_cb, 0, 1, &vp);
    vkCmdBindPipeline(g_cb, VK_PIPELINE_BIND_POINT_GRAPHICS, g_overlay);
    OverlayPush pc = { .target = { (int32_t)d.width, (int32_t)d.height } };
    for (uint32_t i = 0; i < n; i++) {
        pc.rect[0] = d.x0 + paints[i].r.left; pc.rect[1] = d.y0 + paints[i].r.top;
        pc.rect[2] = d.x0 + paints[i].r.right; pc.rect[3] = d.y0 + paints[i].r.bottom;
        const uint8_t *c = paints[i].c;                                /* memory order B, G, R, A; the shader's colour is R, G, B, A */
        pc.color[0] = (float)c[2] / 255.0f; pc.color[1] = (float)c[1] / 255.0f; pc.color[2] = (float)c[0] / 255.0f; pc.color[3] = (float)c[3] / 255.0f;
        VkRect2D sc = { { pc.rect[0], pc.rect[1] }, { (uint32_t)(pc.rect[2] - pc.rect[0]), (uint32_t)(pc.rect[3] - pc.rect[1]) } };
        vkCmdSetScissor(g_cb, 0, 1, &sc);
        vkCmdPushConstants(g_cb, g_olayout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof pc, &pc);
        vkCmdDraw(g_cb, 6, 1, 0, 0);
    }
    vkCmdEndRenderPass(g_cb);
    return submit();
}

/* Paints over the display: by the overlay shader when `shader`, else (the device being the CPU) by the C above - the same bytes, at the
 * CPU's own speed (the self-test times both). */
static void draw_paints(const QDVKPresent *p, const Paint *paints, uint32_t n, bool shader) {
    if (!n) return;
    if (!shader || !paints_vulkan(p, paints, n)) paint_cpu((uint8_t *)p->display, p->displayPitch, paints, n);
}

/* ---- the top layer: the menu bar and open menus --------------------------------------------------------------------------------
 * The Menu Manager draws them in the screen as it always has, and keeps what was under each (a menu's save-under; for the menu bar,
 * the desktop's own backdrop): that makes each one a layer here. At present, what was under it goes back on the display first, window
 * shadows fall on that, then the menu itself goes over it - copied, or blended for translucent menus - and a menu's drop shadow (its
 * saved area less its body) becomes semi-transparent over what was under it. */
#define kMenuOpacity 214                                       /* translucent menus and menu bar: 84% */
static const uint8_t kMenuShadow[4] = { 0, 0, 0, 102 };        /* a menu's drop shadow: black, 40% */

/* Display rows of `r` (clipped to the screen), with the matching row of an r-sized source. */
static bool clip_layer(const QDVKPresent *p, const Rect *r, int32_t *l, int32_t *t, int32_t *rt, int32_t *b) {
    *l = r->left < 0 ? 0 : r->left; *t = r->top < 0 ? 0 : r->top;
    *rt = r->right > (int32_t)p->width ? (int32_t)p->width : r->right; *b = r->bottom > (int32_t)p->height ? (int32_t)p->height : r->bottom;
    return *rt > *l && *b > *t;
}

static void menus_under(const QDVKPresent *p) {
    for (UInt32 i = 0; i < g_nmenus; i++) {
        const QDVKMenuLayer *m = &g_menus[i];
        int32_t l, t, r, b;
        if (!m->under || !clip_layer(p, &m->bounds, &l, &t, &r, &b)) continue;
        for (int32_t y = t; y < b; y++)
            memcpy((uint8_t *)p->display + (size_t)y * p->displayPitch + (size_t)l * 4u,
                   m->under + (size_t)(y - m->bounds.top) * m->underPitch + (size_t)(l - m->bounds.left), (size_t)(r - l) * 4u);
    }
}

static void menus_over(const QDVKPresent *p, bool translucent, bool withShadows, Paint *shadows, uint32_t *ns) {
    for (UInt32 i = 0; i < g_nmenus; i++) {
        const QDVKMenuLayer *m = &g_menus[i];
        int32_t l, t, r, b;
        if (!m->under || !clip_layer(p, &m->body, &l, &t, &r, &b)) continue;
        QDVKRect body = { l, t, r, b };
        QDVKLayer layer = { p->surface, (SInt16)p->surfacePitch, (SInt32)p->width, (SInt32)p->height, 0, 0,
                            (UInt8)(translucent ? kMenuOpacity : 255), false };
        composite_cpu((uint8_t *)p->display, p->displayPitch, &layer, &body, 1);
        /* the drop shadow: the saved area to the right of and below the body, from the shadow's offset (the MDEF draws it shifted) */
        int32_t s = m->bounds.right - m->body.right;
        if (withShadows && s > 0) {
            add_paint(shadows, ns, m->body.right, m->bounds.top + s, m->bounds.right, m->bounds.bottom, (int32_t)p->width, (int32_t)p->height, kMenuShadow);
            add_paint(shadows, ns, m->bounds.left + s, m->body.bottom, m->body.right, m->bounds.bottom, (int32_t)p->width, (int32_t)p->height, kMenuShadow);
        }
    }
}

static QDVKCompositeResult present(const QDVKPresent *p) {
    if (!p || !p->surface || !p->display || !p->width || !p->height) return kQDVKCompositeFailed;
    static Paint paints[MAX_PAINTS];                                    /* static: kept off the stack (one present runs at a time) */
    AppearanceCompositing look;
    Appearance_GetCompositing(&look);
    bool shader = p->path == kQDVKPathVulkan || !g_dev.cpuDevice;
    bool vk = p->path != kQDVKPathCPU && copy_vulkan(p);
    if (!vk) {
        if (p->path == kQDVKPathVulkan) return kQDVKCompositeFailed;
        for (uint32_t y = 0; y < p->height; y++)
            memcpy((uint8_t *)p->display + (size_t)y * p->displayPitch, (const uint8_t *)p->surface + (size_t)y * p->surfacePitch, (size_t)p->width * 4u);
    }
    menus_under(p);                                                     /* what is under the top layer, on the display */
    uint32_t n = look.windowShadows ? shadow_paints((int32_t)p->width, (int32_t)p->height, paints) : 0;
    draw_paints(p, paints, n, vk && shader);
    n = 0;
    menus_over(p, look.translucentMenus, look.windowShadows, paints, &n);                   /* the top layer, and its shadows */
    n = outline_paints((int32_t)p->width, (int32_t)p->height, paints, n);
    draw_paints(p, paints, n, vk && shader);
    static bool told;
    if (vk && !told) {
        told = true;
        QDVK_Log(shader ? "[VK] Compositing Extension: first present on Vulkan (surface to display by vkCmdCopyImage, shadows and outlines by the overlay shader)\n"
                        : "[VK] Compositing Extension: first present on Vulkan (surface to display by vkCmdCopyImage; shadows and outlines blended on the CPU, "
                          "the device being the CPU)\n");
    }
    return vk ? kQDVKCompositeVulkan : kQDVKCompositeCPU;
}

static const QDVKCompositor kCompositor = { kQDVKCompositorVersion, "Compositing Extension", composite, present, toggle_outline, set_scene };

/* The entry the kernel calls once the fragment is loaded. Without Vulkan the extension still composites, on the CPU. */
OSErr InitMain(void);
OSErr InitMain(void) {
    make_shadow_rings();
    g_vulkan = QDVK_GetDeviceInfo(&g_dev) && make_pipelines();
    QDVK_Log(g_vulkan ? "[VK] Compositing Extension: layer and overlay pipelines ready on QuickDraw's Vulkan device\n"
                      : "[VK] Compositing Extension: no Vulkan pipeline; layers are blended on the CPU\n");
    return QDVK_InstallCompositor(&kCompositor) ? noErr : paramErr;
}

/*
 * QDCompositor.h - the Compositing Extension's interface with QuickDraw
 *
 * The compositor is not part of the system: it is the Compositing Extension (System Folder:Extensions, type 'INIT', creator 'CMGR'), a
 * code fragment the kernel loads at startup unless extensions are off. It imports the Vulkan device QuickDraw already uses (one device,
 * so QuickDraw's images are its images) from QuickDrawVulkanLib, and the Vulkan entry points from VulkanLib, then installs itself here.
 * It also presents: the desktop surface to the display, with the outlines (drag ghosts, the selection band, the launch zoom) over it.
 * Without it QuickDraw puts a layer on the screen as a plain copy, which is how a window's pixels always reached the screen, the surface
 * is copied to the display as before, and outlines are XOR frames in the screen: no translucency, nothing more.
 */
#ifndef QD_COMPOSITOR_H
#define QD_COMPOSITOR_H

#include "SystemTypes.h"
#include "QuickDraw/QDVulkan.h"
#include "vulkan/vk_lazarus.h"

/* ---- what QuickDraw lends the extension (QuickDrawVulkanLib) ---- */

/* The device QuickDraw draws with, and the render pass every one of its images is an attachment of (one B8G8R8A8 colour attachment,
 * loaded and stored, layout GENERAL throughout). False: no Vulkan, QuickDraw draws on the CPU. */
typedef struct {
    VkDevice device;
    VkQueue queue;
    UInt32 queueFamily;
    VkRenderPass renderPass;
    Boolean cpuDevice;              /* the device is the CPU (VK_PHYSICAL_DEVICE_TYPE_CPU): its shaders are interpreted */
} QDVKDeviceInfo;
Boolean QDVK_GetDeviceInfo(QDVKDeviceInfo *out);

/* The Vulkan image the pixels at `base` (rowBytes apart) lie in - a GWorld's, or the screen's - with a view for sampling it and a
 * framebuffer for drawing into it, and the pixel (x0, y0) `base` points at. False: those pixels are plain memory. QuickDraw owns all of
 * it: the handles stay valid until the GWorld is disposed (or the screen changes), so the extension keeps none across calls. */
typedef struct {
    VkImage image;
    VkImageView view;
    VkFramebuffer framebuffer;
    UInt32 width, height;
    SInt32 x0, y0;
} QDVKImageInfo;
Boolean QDVK_GetImage(Ptr base, SInt16 rowBytes, QDVKImageInfo *out);

/* A line for the startup log (the serial port). */
void QDVK_Log(const char *line);

/* ---- what the extension gives QuickDraw ---- */

typedef enum { kQDVKCompositeFailed, kQDVKCompositeCPU, kQDVKCompositeVulkan } QDVKCompositeResult;

#define kQDVKCompositorVersion 4
typedef struct {
    UInt32 version;                 /* kQDVKCompositorVersion */
    const char *name;
    /* `layer` source-over onto the pixels at dstBase within the n rectangles, which QuickDraw has already cut to the layer and to the
     * destination (destination pixels). cpuOnly: on the CPU (QuickDraw's self-test compares the two ways). */
    QDVKCompositeResult (*composite)(Ptr dstBase, SInt16 dstRowBytes, const QDVKLayer *layer, const QDVKRect *rects, UInt32 n,
                                     Boolean cpuOnly);
    /* The surface to the display, then the outlines over it (QDVK_Present). */
    QDVKCompositeResult (*present)(const QDVKPresent *present);
    /* Show or take away an outline (QDVK_ToggleOutline). */
    Boolean (*toggleOutline)(const Rect *r);
    /* The screen from above (QDVK_SetScene): the windows' frames, the top layer, what covers windows - for the next present. */
    void (*setScene)(const Rect *frames, UInt32 frameCount, const QDVKMenuLayer *menus, UInt32 menuCount, const Rect *covers,
                     UInt32 coverCount);
} QDVKCompositor;

/* Called by the extension once it is ready; the table must outlive the system (it is the extension's own static data). False: a
 * version QuickDraw does not know. */
Boolean QDVK_InstallCompositor(const QDVKCompositor *compositor);

#endif /* QD_COMPOSITOR_H */

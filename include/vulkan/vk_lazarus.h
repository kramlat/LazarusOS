/*
 * vk_lazarus.h - LazarusOS's additions next to the Khronos Vulkan headers
 *
 * src/Vulkan implements the Vulkan 1.0 entry points declared in vulkan_core.h (the real names and signatures), for now on one device:
 * a CPU device that records command buffers and executes them at vkQueueSubmit. GPU drivers (virtio-gpu, the Radeon INIT) plug in
 * behind the same API later; QuickDraw's GWorlds and then its drawing primitives move onto it in later stages.
 *
 * Stage 1 covers what copying pixels needs: instance and physical-device queries, device and queue, device memory, images (one mip
 * level, one layer, 32-bit colour formats), command pools and buffers, vkCmdClearColorImage / vkCmdCopyImage / vkCmdBlitImage /
 * vkCmdPipelineBarrier, fences, vkQueueSubmit. Device extensions: VK_KHR_external_memory and VK_EXT_external_memory_host (an image over
 * memory that already exists, such as the desktop surface). Not a conformant implementation: no validation, allocation callbacks are ignored (memory
 * comes from the Memory Manager), and anything not listed is deferred.
 */
#ifndef VK_LAZARUS_H
#define VK_LAZARUS_H

#include "vulkan/vulkan_core.h"

/* Run once at startup: drives every implemented entry point through a small clear/copy/blit and checks the pixels; logs [VK]. */
void VK_SelfTest(void);

#endif /* VK_LAZARUS_H */

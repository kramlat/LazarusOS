/* venus.h - Vulkan through the host (Venus over virtio-gpu). See venus.c; the Vulkan entry points are in src/Vulkan/vk_venus.h. */
#ifndef VENUS_H
#define VENUS_H

#include <stdint.h>

/* At virtio-gpu probe: a Venus context and reply stream, an instance and the shared device on the host's GPU (named in the diagnostic
 * log), then the stage 3 self-test. Nothing when the virtio-gpu has no 3D. */
void Venus_Start(void);

/* Memory for the desktop surface in host memory, mapped: at most maxWidth x height pixels whose rows fit QuickDraw's 14-bit rowBytes;
 * *pitch gets the row pitch (the surface is pitch / 4 wide). NULL when Venus is not up. */
void* Venus_SurfaceMemory(uint32_t maxWidth, uint32_t height, uint32_t* pitch);

#endif

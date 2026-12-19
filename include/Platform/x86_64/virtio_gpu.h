/* Declarations for functions defined in src/Platform/x86_64/virtio_gpu.c and used from other files.
 * (Generated from the definitions when the missing-prototypes gate was introduced;
 * edit freely, but keep one declaration per function and no `extern` copies elsewhere.) */
#ifndef INCLUDE_PLATFORM_X86_64_VIRTIO_GPU_H
#define INCLUDE_PLATFORM_X86_64_VIRTIO_GPU_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include "SystemTypes.h"

#ifdef __cplusplus
extern "C" {
#endif

int VirtioGpu_Probe(void);
int VirtioGpu_Present_Ready(void);
int VirtioGpu_GetEdid(uint32_t sc, uint8_t* out, int max);
int VirtioGpu_DisplayInfo(uint32_t sc, uint32_t* w, uint32_t* h);
uint32_t* VirtioGpu_SetMode(uint32_t sc, uint32_t w, uint32_t h);
void VirtioGpu_Present(uint32_t sc);
/* Page flipping for a scanout recomposed whole every frame: a second resource (EnableFlip, again after each SetMode), the buffer to
 * build the next frame in (BackBuffer), and Flip - transfer it, show it, flush; then the two trade places. */
int       VirtioGpu_EnableFlip(uint32_t sc);
/* For the Venus driver (venus.c): the features accepted, one command (request and reply at most 2048 bytes each; the reply's type),
 * a context's command stream (SUBMIT_3D), and the host-visible memory window. */
uint32_t VirtioGpu_Features(void);
uint32_t VirtioGpu_Command(const void* req, uint32_t len, void* reply, uint32_t rlen);
uint32_t VirtioGpu_Submit3D(uint32_t ctx, const void* stream, uint32_t len, uint64_t fence);
volatile uint8_t* VirtioGpu_HostWindow(uint64_t* len);
uint32_t* VirtioGpu_BackBuffer(uint32_t sc);
void      VirtioGpu_Flip(uint32_t sc);
int VirtioGpu_PciPresent(void);

#ifdef __cplusplus
}
#endif

#endif /* INCLUDE_PLATFORM_X86_64_VIRTIO_GPU_H */

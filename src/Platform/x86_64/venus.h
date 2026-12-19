/* venus.h - Vulkan through the host (Venus over virtio-gpu). See venus.c. */
#ifndef VENUS_H
#define VENUS_H

/* At virtio-gpu probe: a Venus context and reply stream, an instance and device on the host's GPU (named in the diagnostic log),
 * then the stage 3 self-test: real drawing on the host read back through host memory mapped into the guest. Nothing when the
 * virtio-gpu has no 3D. */
void Venus_Start(void);

#endif

/* venus.h - Vulkan through the host (Venus over virtio-gpu). See venus.c. */
#ifndef VENUS_H
#define VENUS_H

/* Stage 2: a Venus context and reply stream, then vkCreateInstance, vkEnumeratePhysicalDevices and vkGetPhysicalDeviceProperties on the
 * host; the host's GPU goes to the diagnostic log. Nothing when the virtio-gpu has no 3D. */
void Venus_Stage2(void);

#endif

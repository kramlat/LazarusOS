/* Declarations for src/Platform/x86_64/virtio_input.c (the Virtio Input Extension's driver). */
#ifndef INCLUDE_PLATFORM_X86_64_VIRTIO_INPUT_H
#define INCLUDE_PLATFORM_X86_64_VIRTIO_INPUT_H

#ifdef __cplusplus
extern "C" {
#endif

int VirtioInput_Probe(void);     /* every virtio-input device on the bus (tablet, mouse, keyboard); how many were started */
void VirtioInput_Poll(void);     /* hand their events to the Event Manager; called once per pass of the main loop */
int VirtioInput_HasTablet(void); /* 1 if one of them reports absolute positions */

#ifdef __cplusplus
}
#endif

#endif /* INCLUDE_PLATFORM_X86_64_VIRTIO_INPUT_H */

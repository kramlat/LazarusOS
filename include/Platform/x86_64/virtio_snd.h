/* Declarations for functions defined in src/Platform/x86_64/virtio_snd.c and used from other files.
 * (Generated from the definitions when the missing-prototypes gate was introduced;
 * edit freely, but keep one declaration per function and no `extern` copies elsewhere.) */
#ifndef INCLUDE_PLATFORM_X86_64_VIRTIO_SND_H
#define INCLUDE_PLATFORM_X86_64_VIRTIO_SND_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include "SystemTypes.h"

#ifdef __cplusplus
extern "C" {
#endif

int VirtioSnd_Probe(void);
int VirtioSnd_Ready(void);
int VirtioSnd_Play(const void* pcm, uint32_t bytes);
void VirtioSnd_Drain(void);

#ifdef __cplusplus
}
#endif

#endif /* INCLUDE_PLATFORM_X86_64_VIRTIO_SND_H */

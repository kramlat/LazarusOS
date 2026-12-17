/*
 * SoundBackend.h - Runtime-selectable sound backends
 */

#pragma once

#include "SystemTypes.h"

typedef enum SoundBackendType {
    kSoundBackendNone = 0,
    kSoundBackendHDA,
    kSoundBackendSB16,
    kSoundBackendVirtio
} SoundBackendType;

typedef struct SoundBackendOps {
    SoundBackendType type;
    const char* name;
    OSErr (*init)(void);
    void (*shutdown)(void);
    OSErr (*play_pcm)(const uint8_t* data,
                      uint32_t sizeBytes,
                      uint32_t sampleRate,
                      uint8_t channels,
                      uint8_t bitsPerSample);
    void (*stop)(void);
} SoundBackendOps;

const SoundBackendOps* SoundBackend_GetOps(SoundBackendType type);
const char* SoundBackend_Name(SoundBackendType type);


/* Backends come from extensions: each driver's extension registers its ops when it loads (the Virtio Audio
 * Extension registers virtio-sound, the Soundblaster 16 Extension registers the SB16). The Sound Manager
 * tries them in registration order and uses the first that initializes. */
#define SOUND_BACKEND_MAX 4
int SoundBackend_Register(const SoundBackendOps* ops);               /* 0 on success */
int SoundBackend_RegisteredCount(void);
const SoundBackendOps* SoundBackend_Registered(int index);

void SoundBackend_RegisterVirtio(void);   /* called by the Virtio Audio Extension when it loads */
void SoundBackend_RegisterHDA(void);      /* called by the HD Audio Extension when it loads */
void SoundBackend_RegisterSB16(void);     /* called by the Soundblaster 16 Extension when it loads */

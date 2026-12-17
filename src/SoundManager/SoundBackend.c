#include "SystemTypes.h"

#include "SoundManager/SoundBackend.h"
#include "SoundManager/SoundLogging.h"
#include "SoundManager/SoundBackend_HDA.h"
#include "SoundManager/SoundBackend_SB16.h"
#include "SoundManager/SoundBackend_Virtio.h"

/* Forward declarations of backend ops */

static const SoundBackendOps* g_registered[SOUND_BACKEND_MAX];
static int g_registeredCount;

int SoundBackend_Register(const SoundBackendOps* ops)
{
    if (!ops || g_registeredCount >= SOUND_BACKEND_MAX) return -1;
    for (int i = 0; i < g_registeredCount; i++) if (g_registered[i] == ops) return 0;
    g_registered[g_registeredCount++] = ops;
    return 0;
}
int SoundBackend_RegisteredCount(void) { return g_registeredCount; }
const SoundBackendOps* SoundBackend_Registered(int index) { return (index >= 0 && index < g_registeredCount) ? g_registered[index] : NULL; }

const SoundBackendOps* SoundBackend_GetOps(SoundBackendType type)
{
    switch (type) {
        case kSoundBackendHDA:
            return &kSoundBackendOps_HDA;
        case kSoundBackendSB16:
            return &kSoundBackendOps_SB16;
        case kSoundBackendVirtio:
            return &kSoundBackendOps_Virtio;
        default:
            return NULL;
    }
}

const char* SoundBackend_Name(SoundBackendType type)
{
    switch (type) {
        case kSoundBackendHDA:
            return "Intel HDA";
        case kSoundBackendSB16:
            return "Sound Blaster 16";
        case kSoundBackendVirtio:
            return "Virtio Sound";
        default:
            return "None";
    }
}


/* What the extensions call when they load (the kernel reaches these through the ROM import table). */
void SoundBackend_RegisterVirtio(void) { SoundBackend_Register(&kSoundBackendOps_Virtio); }
void SoundBackend_RegisterHDA(void)    { SoundBackend_Register(&kSoundBackendOps_HDA); }
void SoundBackend_RegisterSB16(void)   { SoundBackend_Register(&kSoundBackendOps_SB16); }

/* SoundBackend_Virtio.c - the Sound Manager backend over the virtio-sound driver (Virtio Audio Extension).
 * The device takes 16-bit stereo at 44.1 kHz; whatever the sound is, it is converted to that here. */
#include "SystemTypes.h"
#include "SoundManager/SoundBackend.h"
#include "SoundManager/SoundLogging.h"
#include <stdint.h>

extern int VirtioSnd_Ready(void);
extern int VirtioSnd_Play(const void* pcm, uint32_t bytes);

#define OUT_RATE 44100
#define CHUNK_FRAMES 1024

static OSErr Virtio_Init(void) { return VirtioSnd_Ready() ? noErr : -1; }
static void Virtio_Shutdown(void) {}
static void Virtio_Stop(void) {}

static OSErr Virtio_PlayPCM(const uint8_t* data, uint32_t sizeBytes, uint32_t sampleRate, uint8_t channels, uint8_t bitsPerSample)
{
    if (!data || !sizeBytes || !sampleRate || !channels || (bitsPerSample != 8 && bitsPerSample != 16)) return paramErr;
    uint32_t bps = bitsPerSample / 8, frameBytes = bps * channels, frames = sizeBytes / frameBytes;
    uint64_t outFrames = (uint64_t)frames * OUT_RATE / sampleRate;
    static int16_t chunk[CHUNK_FRAMES * 2];
    uint64_t done = 0;
    while (done < outFrames) {
        uint32_t n = outFrames - done > CHUNK_FRAMES ? CHUNK_FRAMES : (uint32_t)(outFrames - done);
        for (uint32_t i = 0; i < n; i++) {
            uint32_t src = (uint32_t)((done + i) * sampleRate / OUT_RATE); if (src >= frames) src = frames - 1;   /* nearest sample */
            int32_t v[2];
            for (int c = 0; c < 2; c++) {
                const uint8_t* p = data + (uint64_t)src * frameBytes + (c < channels ? c : 0) * bps;
                v[c] = bitsPerSample == 8 ? ((int32_t)p[0] - 128) << 8 : (int16_t)(p[0] | (p[1] << 8));
            }
            chunk[2 * i] = (int16_t)v[0]; chunk[2 * i + 1] = (int16_t)v[1];
        }
        if (VirtioSnd_Play(chunk, n * 4) != 0) return -1;
        done += n;
    }
    return noErr;
}

const SoundBackendOps kSoundBackendOps_Virtio = {
    .type = kSoundBackendVirtio, .name = "Virtio Sound",
    .init = Virtio_Init, .shutdown = Virtio_Shutdown, .play_pcm = Virtio_PlayPCM, .stop = Virtio_Stop
};

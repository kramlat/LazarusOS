#include "SoundManager/SoundEffects.h"

#include <stddef.h>

#include "SoundManager/SoundManager.h"
#include "SoundManager/SoundLogging.h"
#include "sound_effect_data.h"
#include "boot_chime_data.h"

/* PC speaker fallback */
extern void PCSpkr_Beep(uint32_t frequency, uint32_t duration_ms);

extern OSErr SoundManager_PlayPCM(const uint8_t* data,
                                  uint32_t sizeBytes,
                                  uint32_t sampleRate,
                                  uint8_t channels,
                                  uint8_t bitsPerSample);

typedef struct {
    const uint8_t* data;
    uint32_t sizeBytes;
    uint32_t sampleRate;
    uint8_t channels;
    uint8_t bitsPerSample;
    uint32_t fallbackFrequency;
    uint32_t fallbackDurationMs;
} SoundEffectDataEntry;

#define EFFECT_ENTRY(dataName, rateMacro, channelMacro, bitsMacro, sizeMacro, freq, dur) \
    { dataName, sizeMacro, rateMacro, channelMacro, bitsMacro, freq, dur }

static const SoundEffectDataEntry kSoundEffectTable[kSoundEffectCount] = {
    [kSoundEffectStartupChime] = {
        gBootChimePCM,
        BOOT_CHIME_DATA_SIZE,
        BOOT_CHIME_SAMPLE_RATE,
        BOOT_CHIME_CHANNELS,
        BOOT_CHIME_BITS_PER_SAMPLE,
        0, 0  /* No fallback beep for startup chime - keep chime sound only */
    },
    [kSoundEffectBeep] = {                        /* Simple Beep is the startup chime */
        gBootChimePCM, BOOT_CHIME_DATA_SIZE, BOOT_CHIME_SAMPLE_RATE, BOOT_CHIME_CHANNELS, BOOT_CHIME_BITS_PER_SAMPLE,
        1000, 200
    },
    [kSoundEffectAlertCaution] = EFFECT_ENTRY(gCautionPCM, SOUND_CAUTION_SAMPLE_RATE, SOUND_CAUTION_CHANNELS,
                                              SOUND_CAUTION_BITS_PER_SAMPLE, SOUND_CAUTION_DATA_SIZE,
                                              1200, 250),
    [kSoundEffectAlertStop] = EFFECT_ENTRY(gStopPCM, SOUND_STOP_SAMPLE_RATE, SOUND_STOP_CHANNELS,
                                          SOUND_STOP_BITS_PER_SAMPLE, SOUND_STOP_DATA_SIZE,
                                          600, 250),
    [kSoundEffectAlertNote] = EFFECT_ENTRY(gNotePCM, SOUND_NOTE_SAMPLE_RATE, SOUND_NOTE_CHANNELS,
                                          SOUND_NOTE_BITS_PER_SAMPLE, SOUND_NOTE_DATA_SIZE,
                                          750, 250),
    [kSoundEffectMenuSelect] = EFFECT_ENTRY(gTickPCM, SOUND_TICK_SAMPLE_RATE, SOUND_TICK_CHANNELS,
                                           SOUND_TICK_BITS_PER_SAMPLE, SOUND_TICK_DATA_SIZE,
                                           900, 120),
    [kSoundEffectDroplet] = EFFECT_ENTRY(gTickPCM, SOUND_TICK_SAMPLE_RATE, SOUND_TICK_CHANNELS,
                                         SOUND_TICK_BITS_PER_SAMPLE, SOUND_TICK_DATA_SIZE,
                                         900, 120),
    [kSoundEffectQuack] = EFFECT_ENTRY(gStopPCM, SOUND_STOP_SAMPLE_RATE, SOUND_STOP_CHANNELS,
                                       SOUND_STOP_BITS_PER_SAMPLE, SOUND_STOP_DATA_SIZE,
                                       600, 250),
    [kSoundEffectWildEep] = EFFECT_ENTRY(gCautionPCM, SOUND_CAUTION_SAMPLE_RATE, SOUND_CAUTION_CHANNELS,
                                         SOUND_CAUTION_BITS_PER_SAMPLE, SOUND_CAUTION_DATA_SIZE,
                                         1200, 250),
    [kSoundEffectIndigo] = EFFECT_ENTRY(gNotePCM, SOUND_NOTE_SAMPLE_RATE, SOUND_NOTE_CHANNELS,
                                        SOUND_NOTE_BITS_PER_SAMPLE, SOUND_NOTE_DATA_SIZE,
                                        750, 250)
};

OSErr SoundEffects_Play(SoundEffectId effect)
{
    if (effect < 0 || effect >= kSoundEffectCount) {
        return paramErr;
    }

    const SoundEffectDataEntry* entry = &kSoundEffectTable[effect];
    if (!entry->data || entry->sizeBytes == 0) {
        return paramErr;
    }

    OSErr err = SoundManager_PlayPCM(entry->data,
                                     entry->sizeBytes,
                                     entry->sampleRate,
                                     entry->channels,
                                     entry->bitsPerSample);
    if (err != noErr) {
        if (entry->fallbackDurationMs > 0) {
            PCSpkr_Beep(entry->fallbackFrequency, entry->fallbackDurationMs);
        }
    }
    return err;
}

/* Declarations shared between SoundManagerBareMetal and its users. */
#ifndef LAZARUS_SOUNDMANAGERBAREMETAL_H
#define LAZARUS_SOUNDMANAGERBAREMETAL_H

#include "SystemTypes.h"

extern OSErr SoundManager_PlayPCM(const uint8_t* data,
                                  uint32_t sizeBytes,
                                  uint32_t sampleRate,
                                  uint8_t channels,
                                  uint8_t bitsPerSample);
extern void SysBeep(SInt16 duration);


/* Shared with other source files (formerly extern copies) */
extern OSErr SoundManagerInit(void);
extern void SoundManager_SetAlertEffect(int);

#endif /* LAZARUS_SOUNDMANAGERBAREMETAL_H */

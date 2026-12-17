/* hda.h - Intel High Definition Audio controller + generic codec driver (x86_64). */
#ifndef INCLUDE_PLATFORM_X86_64_HDA_H
#define INCLUDE_PLATFORM_X86_64_HDA_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

int  Hda_Probe(void);                                   /* find a controller with an analog output, bring it up; 1 on success */
int  Hda_Ready(void);
int  Hda_Play(const void* pcm, uint32_t bytes);         /* 16-bit stereo 48 kHz; blocks while the ring is full */
void Hda_Drain(void);                                   /* wait until everything queued has played, then stop the stream */

#ifdef __cplusplus
}
#endif

#endif

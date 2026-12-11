/* Declarations shared between QuickDrawCore and its users. */
#ifndef LAZARUS_QUICKDRAWCORE_H
#define LAZARUS_QUICKDRAWCORE_H

#include "SystemTypes.h"

extern void ClipRect(const Rect* r);
extern void EraseRect(const Rect* r);
extern void FrameRect(const Rect* r);
extern void GetClip(RgnHandle rgn);
extern void GetPort(GrafPtr* port);
extern void InvertRect(const Rect* r);
extern void LineTo(short h, short v);
extern void MoveTo(short h, short v);
extern void PenMode(SInt16 mode);
extern void PenPat(const Pattern* pat);
extern void PenSize(short width, short height);
extern void SetClip(RgnHandle rgn);
extern void SetPort(GrafPtr port);
extern void UpdateBackgroundPattern(const Pattern* pat);
extern GrafPtr g_currentPort;


/* Shared with other source files (formerly extern copies) */
extern void FrameOval(const Rect *r);
extern void PaintRect(const Rect *r);
extern void QD_GetLastInvertRect(short* left, short* right);

#endif /* LAZARUS_QUICKDRAWCORE_H */

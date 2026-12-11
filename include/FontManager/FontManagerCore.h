/* Declarations shared between FontManagerCore and its users. */
#ifndef LAZARUS_FONTMANAGERCORE_H
#define LAZARUS_FONTMANAGERCORE_H

#include "SystemTypes.h"

extern void DrawText(const void* textBuf, SInt16 firstByte, SInt16 byteCount);
extern void DrawTextUTF8(const char* utf8, short byteCount);
extern void FM_DrawChicagoCharInternal(short x, short y, unsigned char ch, uint32_t color);
extern short StringWidth(ConstStr255Param s);
extern void TextFont(short font);
extern void TextSize(short size);
extern short TextWidth(const void* textBuf, short firstByte, short byteCount);


/* Shared with other source files (formerly extern copies) */

#endif /* LAZARUS_FONTMANAGERCORE_H */

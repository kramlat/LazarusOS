/* TextUtils.h - Carbon's TextUtils.h: Pascal strings, the conversions to and from C strings, the PL string calls, and PSTR.
 * Ring-3 programs get the calls from CarbonLib. (Moved out of System71StdLib.h.) */
#ifndef TEXTUTILS_H
#define TEXTUTILS_H
#include "SystemTypes.h"

void c2pstrcpy(unsigned char* pstr, const char* cstr);
void p2cstrcpy(char* cstr, const unsigned char* pstr);
unsigned char* CopyCStringToPascal(const char* src, unsigned char* dst);
char* CopyPascalStringToC(const unsigned char* src, char* dst);
unsigned char PLstrlen(const unsigned char* str);
int PLstrcmp(const unsigned char* str1, const unsigned char* str2);
void PLstrcpy(unsigned char* dst, const unsigned char* src);
void PLstrcat(unsigned char* dst, const unsigned char* src);

/*
 * PSTR - a Pascal string from a C literal, counted by the compiler.
 *
 * Pascal strings were written out by hand as "\010Mute Sound", with the
 * length in octal in front of the text. Whenever the text was edited the
 * count had to be edited too, and three separate sweeps of this tree have
 * found places where it had not been: labels truncated mid-word, and lengths
 * longer than their text, which reads past the literal into whatever the
 * linker put next.
 *
 * This takes the count away from the author. The compound literal lays out a
 * length byte followed by the text, and sizeof does the counting, so the two
 * cannot disagree. Both members are char-aligned, so nothing is padded
 * between them and the result is exactly a Pascal string.
 *
 *     NewControl(w, &r, PSTR("Mute Sound"), ...);
 */
#define PSTR(lit) ((ConstStr255Param)&(const struct { \
        unsigned char len;                            \
        char txt[sizeof(lit)];                        \
    }){ (unsigned char)(sizeof(lit) - 1), lit })

#endif /* TEXTUTILS_H */

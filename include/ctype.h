/* ctype.h - character classes, the C locale (ring-3 programs get them from POSIXLib; the kernel has its own, System71StdLib.c). */
#ifndef _CTYPE_H_
#define _CTYPE_H_

int isalnum(int c);
int isalpha(int c);
int isblank(int c);
int iscntrl(int c);
int isdigit(int c);
int isgraph(int c);
int islower(int c);
int isprint(int c);
int ispunct(int c);
int isspace(int c);
int isupper(int c);
int isxdigit(int c);
int isascii(int c);
int toascii(int c);
int toupper(int c);
int tolower(int c);

#endif

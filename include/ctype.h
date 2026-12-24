/* ctype.h - character classes, the C locale (ring-3 programs get them from POSIXLib). */
#ifndef _CTYPE_H_
#define _CTYPE_H_

int isdigit(int c);
int isalpha(int c);
int isalnum(int c);
int isspace(int c);
int isupper(int c);
int islower(int c);
int toupper(int c);
int tolower(int c);

#endif

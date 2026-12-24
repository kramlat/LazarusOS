/* pwdb.h - the account files (passwd, group, shadow, gshadow in System Folder:Posix Files:etc) and the password hash.
 * Pure functions on text in memory, so the kernel and the tools share them. A line is "a:b:c:..."; the hash of a password is
 * "$lz5$<salt>$<64 hex digits>" (SHA-256 of salt, ':' and the password, then 4999 rounds of SHA-256 over the last digest,
 * the salt and the password); scripts/lzpasswd.pl makes the same. */
#ifndef POSIX_PWDB_H
#define POSIX_PWDB_H
#include <stdint.h>
#include <stdbool.h>

enum { kPwLineMax = 256, kPwFields = 8, kPwHashMax = 128 };

bool Pw_FindLine(const char* text, uint32_t length, const char* name, char* line);          /* the first line whose first field is name, copied (NUL ended) to line[kPwLineMax] */
int  Pw_Split(char* line, char* fields[kPwFields]);                                          /* cuts the line at its colons in place; the number of fields */
bool Pw_NextLine(const char** cursor, const char* end, char* line);                          /* the next non-comment line of the text, copied to line[kPwLineMax] */
void Pw_Hash(const char* salt, const char* password, char* out);                             /* out[kPwHashMax] */
bool Pw_Verify(const char* stored, const char* password);                                    /* "" accepts any password; "!" and "*" (locked) none */

#endif

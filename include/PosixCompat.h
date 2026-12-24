/* PosixCompat.h - the POSIX calls the kernel's own C library provides (System71StdLib.c), for code that is still linked into the system.
 * Transitional: ring-3 programs get these from POSIXLib, and this header goes when the code that includes it has moved there.
 * (Moved out of System71StdLib.h.) */
#ifndef POSIXCOMPAT_H
#define POSIXCOMPAT_H
#include <stdint.h>
#include <stddef.h>

/* Types, when the system headers have not defined them */
#ifndef __useconds_t_defined
#define __useconds_t_defined
typedef uint32_t useconds_t;
#endif
#ifndef __ssize_t_defined
#define __ssize_t_defined
typedef int32_t ssize_t;
#endif
#ifndef __off_t_defined
#define __off_t_defined
typedef int32_t off_t;
#endif

/* <strings.h> */
void bzero(void* s, size_t n);
void bcopy(const void* src, void* dest, size_t n);
int bcmp(const void* s1, const void* s2, size_t n);
char* index(const char* s, int c);
char* rindex(const char* s, int c);

/* <libgen.h> */
char* basename(const char* path);
char* dirname(const char* path);

/* <unistd.h>, <fcntl.h> */
int getopt(int argc, char* const argv[], const char* optstring);
unsigned int sleep(unsigned int seconds);
int usleep(useconds_t usec);
int open(const char* pathname, int flags, ...);
int close(int fd);
ssize_t read(int fd, void* buf, size_t count);
ssize_t write(int fd, const void* buf, size_t count);
/* Note: lseek is declared in unistd.h (system header) with possibly different off_t type */

/* <arpa/inet.h> */
uint16_t htons(uint16_t hostshort);
uint32_t htonl(uint32_t hostlong);
uint16_t ntohs(uint16_t netshort);
uint32_t ntohl(uint32_t netlong);

#endif /* POSIXCOMPAT_H */

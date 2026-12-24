/*
 * stdlib.h - Minimal standard library for bare-metal ARM64 kernel
 */

#ifndef _STDLIB_H_
#define _STDLIB_H_

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Memory allocation (minimal - just declarations) */
void *malloc(size_t size);
void *calloc(size_t nmemb, size_t size);
void *realloc(void *ptr, size_t size);
void free(void *ptr);
void qsort(void *base, size_t nmemb, size_t size, int (*compar)(const void *, const void *));

/* Conversion functions */
int atoi(const char *nptr);
long atol(const char *nptr);
long strtol(const char *nptr, char **endptr, int base);

/* Utility functions */
void abort(void);
void exit(int status);

/* Integer absolute value functions */
int abs(int x);
long labs(long x);

/* Conversion */
double atof(const char *str);
unsigned long strtoul(const char *str, char **endptr, int base);

/* Environment */
int atexit(void (*func)(void));
char *getenv(const char *name);
int setenv(const char *name, const char *value, int overwrite);
int unsetenv(const char *name);

/* Searching and random numbers */
void *bsearch(const void *key, const void *base, size_t nmemb, size_t size, int (*compar)(const void *, const void *));
void srand(unsigned int seed);
int rand(void);

/* Division */
#ifndef _DIV_T
#define _DIV_T
typedef struct { int quot; int rem; } div_t;
#endif
#ifndef _LDIV_T
#define _LDIV_T
typedef struct { long quot; long rem; } ldiv_t;
#endif
div_t div(int numer, int denom);
ldiv_t ldiv(long numer, long denom);

#ifdef __cplusplus
}
#endif

#endif /* _STDLIB_H_ */

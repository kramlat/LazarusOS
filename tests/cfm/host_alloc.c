/* Executable memory for the CFM host test: the loaded fragment is run, so its block must be executable. Kept apart from CFM.c
 * because the system headers used here clash with the toolbox's SystemTypes.h. */
#include <stddef.h>
#include <stdint.h>
#include <sys/mman.h>

void* cfm_host_alloc(size_t n);
void cfm_host_free(void* q);

void* cfm_host_alloc(size_t n) {
    size_t total = n + 16;
    uint8_t* p = mmap(NULL, total, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (p == MAP_FAILED) return NULL;
    *(size_t*)p = total;
    return p + 16;
}

void cfm_host_free(void* q) {
    uint8_t* p = (uint8_t*)q - 16;
    munmap(p, *(size_t*)p);
}

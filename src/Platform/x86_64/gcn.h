/* gcn.h - a SPIR-V compute shader compiler for AMD GCN 3 (Polaris, gfx803). See gcn.c for the subset it takes. */
#ifndef GCN_H
#define GCN_H
#include <stdint.h>
#include <stdbool.h>

/* How the dispatcher sets a compiled shader up: user SGPRs 0..15 hold four buffer descriptors (binding b in s[4b..4b+3], set 0), then
 * the workgroup ids in s16..s18 and the local ids in v0..v2. */
enum { kGcnUserSgprs = 16, kGcnMaxBindings = 4 };

typedef struct {
    uint32_t codeDwords;           /* written to the caller's buffer */
    uint32_t vgprs, sgprs;         /* registers used (counts) */
    uint32_t localSize[3];         /* from the entry point's LocalSize */
    uint32_t bindingMask;          /* which bindings the shader uses */
} GcnShader;

/* Compiles the first GLCompute entry point of a SPIR-V module into out[outMax]. false: why is in err. */
bool Gcn_CompileSpirv(const uint32_t* spv, uint32_t words, uint32_t* out, uint32_t outMax, GcnShader* info, char* err, int errMax);

#endif

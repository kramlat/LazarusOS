/* gcn_test.c - host harness: compile a SPIR-V file with gcn.c and print the code as bytes for llvm-mc to disassemble. */
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include "../../src/Platform/x86_64/gcn.h"
int main(int argc, char** argv) {
    if (argc < 2) return 2;
    FILE* f = fopen(argv[1], "rb"); if (!f) return 2;
    static uint32_t spv[65536], out[4096];
    size_t n = fread(spv, 4, 65536, f); fclose(f);
    GcnShader sh; char err[256];
    if (!Gcn_CompileSpirv(spv, (uint32_t)n, out, 4096, &sh, err, sizeof err)) { fprintf(stderr, "compile failed: %s\n", err); return 1; }
    fprintf(stderr, "ok: %u dwords, %u vgprs, %u sgprs, local %ux%ux%u, bindings 0x%x\n", sh.codeDwords, sh.vgprs, sh.sgprs, sh.localSize[0], sh.localSize[1], sh.localSize[2], sh.bindingMask);
    for (uint32_t i = 0; i < sh.codeDwords; i++) printf("0x%02x 0x%02x 0x%02x 0x%02x\n", out[i] & 0xFF, (out[i] >> 8) & 0xFF, (out[i] >> 16) & 0xFF, out[i] >> 24);
    return 0;
}

/*
 * vk_spirv.h - the CPU device's SPIR-V interpreter (internal to src/Vulkan)
 *
 * Runs vertex and fragment shaders compiled for Vulkan 1.0 (glslc -O), one invocation at a time. It covers the instructions
 * QuickDraw's brush shaders compile to and the common integer, float, logical and control-flow ones around them; a module that
 * uses anything else is refused at vkCreateShaderModule, never half-run. No function calls (glslc -O inlines), no images or
 * samplers yet, no loops longer than the step limit.
 */
#ifndef VK_SPIRV_H
#define VK_SPIRV_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct lzspv_module lzspv_module;

typedef struct {
    const uint8_t *push;            /* push-constant bytes */
    uint32_t push_size;
    int32_t vertex_index, instance_index;
    float frag_coord[4];
    float position[4];              /* out: gl_Position (vertex) */
    float color[4];                 /* out: location 0 (fragment) */
    bool discarded;                 /* out: OpKill */
} lzspv_io;

lzspv_module *lzspv_load(const uint32_t *code, size_t words, char *why, size_t why_len);
void lzspv_free(lzspv_module *m);
bool lzspv_has_entry(const lzspv_module *m, const char *name, uint32_t model);   /* model: 0 vertex, 4 fragment */
bool lzspv_run(lzspv_module *m, const char *entry, uint32_t model, lzspv_io *io);

#endif /* VK_SPIRV_H */

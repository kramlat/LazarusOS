# make -C tests/gcn test: compile the sample shaders and disassemble the result with LLVM (gfx803)
SRC = ../../src/Platform/x86_64
CFLAGS = -std=c2x -Wall -Wextra -I../../src
gcn_test: gcn_test.c $(SRC)/gcn.c $(SRC)/gcn.h
	$(CC) $(CFLAGS) -o $@ gcn_test.c $(SRC)/gcn.c
%.spv: %.comp
	glslc --target-env=vulkan1.1 -O -fshader-stage=compute $< -o $@
%.O0.spv: %.comp
	glslc --target-env=vulkan1.1 -O0 -fshader-stage=compute $< -o $@
test: gcn_test k1.spv k2.spv k1.O0.spv k2.O0.spv
	@for k in k1 k2 k1.O0 k2.O0; do echo "== $$k"; ./gcn_test $$k.spv | llvm-mc -disassemble -triple=amdgcn -mcpu=gfx803 | grep -v '^\s*\.text'; done

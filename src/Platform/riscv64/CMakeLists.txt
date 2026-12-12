# RISC-V 64 kernel for the QEMU virt machine, built with the riscv64-elf cross toolchain:
#   cmake --preset riscv64 && cmake --build --preset riscv64
# into build/riscv64, apart from the other kernels. Direct boot (OpenSBI loads the ELF): --target run.
add_executable(kernel_rv64 boot.S uart.c main.c)
set_target_properties(kernel_rv64 PROPERTIES SUFFIX ".elf" LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/link.ld")
target_compile_options(kernel_rv64 PRIVATE
    $<$<COMPILE_LANGUAGE:C>:-std=c2x -ffreestanding -fno-builtin -fno-stack-protector -O2 -Wall -Wextra -Werror
        -Wmissing-prototypes -Wmissing-declarations -Wshadow -Wstrict-prototypes -Wold-style-definition -Wcast-qual
        -Wpointer-arith -Wundef -Wvla>
    -mcmodel=medany -Wa,--noexecstack)
target_link_options(kernel_rv64 PRIVATE -nostdlib -nostartfiles -static -T "${CMAKE_CURRENT_SOURCE_DIR}/link.ld"
    -Wl,-z,noexecstack -Wl,--no-warn-rwx-segments)

set(LAZARUS_QEMU_DISPLAY "none" CACHE STRING "QEMU -display backend for the run target")
add_custom_target(run
    COMMAND qemu-system-riscv64 -M virt -m 512M -smp 1 -nographic -serial mon:stdio -display ${LAZARUS_QEMU_DISPLAY}
            -kernel "$<TARGET_FILE:kernel_rv64>"
    DEPENDS kernel_rv64 USES_TERMINAL VERBATIM)

# The UEFI loader.
add_subdirectory("${CMAKE_SOURCE_DIR}/efi/riscv64" efi)

# The code fragments of this CPU that go into the fat files (cmake/Fragment.cmake).
include(Fragment)
include(UserLibs)
lz_fragment(AppearanceLib "${CMAKE_SOURCE_DIR}/src/Appearance/Appearance.c")
lz_fragment(MemoryLib "${CMAKE_SOURCE_DIR}/src/UserLib/MemoryLib.c")
lz_fragment(ResourceLib "${CMAKE_SOURCE_DIR}/src/UserLib/ResourceLib.c" IMPORT ${LZ_RESOURCELIB_IMPORTS})

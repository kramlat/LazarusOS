# ARM64 kernel (Raspberry Pi 3/4/5 and the QEMU virt machine). Built with the aarch64-elf cross toolchain; configure it with
#   cmake --preset arm64 && cmake --build --preset arm64
# into build/arm64, apart from the x86_64 build. LAZARUS_ARM64_QEMU selects the QEMU virt UART/virtio drivers over the Pi ones.
option(LAZARUS_ARM64_QEMU "Build for the QEMU virt machine instead of a Raspberry Pi" ON)

set(A64_ASM exceptions.S platform_boot.S)
if(LAZARUS_ARM64_QEMU)
    set(A64_C hal_boot.c uart_qemu.c timer.c gic.c dtb.c cache.c mmu.c string.c printf.c exception_handlers.c virtio_gpu.c virtio_pci.c)
    set(A64_LINK_SCRIPT link_qemu.ld)
else()
    set(A64_C hal_boot.c uart.c timer.c gic.c mailbox.c framebuffer.c dtb.c cache.c mmu.c string.c printf.c exception_handlers.c)
    set(A64_LINK_SCRIPT link.ld)
endif()
list(APPEND A64_C kernel_stub.c)

add_executable(kernel8 ${A64_ASM} ${A64_C})
set_target_properties(kernel8 PROPERTIES SUFFIX ".elf")
target_include_directories(kernel8 PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}/../.." "${CMAKE_SOURCE_DIR}/include")
target_compile_options(kernel8 PRIVATE
    $<$<COMPILE_LANGUAGE:C>:-std=c2x -ffreestanding -fno-builtin -fno-stack-protector -O2 -Wall -Wextra>
    -mcpu=cortex-a53 -mtune=cortex-a53 -Wa,--noexecstack)
if(LAZARUS_ARM64_QEMU)
    target_compile_definitions(kernel8 PRIVATE QEMU_BUILD)
endif()
target_link_options(kernel8 PRIVATE -nostdlib -nostartfiles -T "${CMAKE_CURRENT_SOURCE_DIR}/${A64_LINK_SCRIPT}" -Wl,-z,noexecstack)

add_custom_command(TARGET kernel8 POST_BUILD
    COMMAND "${CMAKE_OBJCOPY}" -O binary "$<TARGET_FILE:kernel8>" "$<TARGET_FILE_DIR:kernel8>/kernel8.img"
    COMMENT "kernel8.img")

# Direct boot (QEMU loads the ELF itself, no firmware): --target run.
set(LAZARUS_QEMU_DISPLAY "none" CACHE STRING "QEMU -display backend for the run target")
add_custom_target(run
    COMMAND qemu-system-aarch64 -M virt -cpu cortex-a53 -m 1G -device virtio-gpu-pci -serial stdio -display ${LAZARUS_QEMU_DISPLAY}
            -kernel "$<TARGET_FILE:kernel8>"
    DEPENDS kernel8 USES_TERMINAL VERBATIM)

# The UEFI loader.
add_subdirectory("${CMAKE_SOURCE_DIR}/efi/aarch64" efi)

# The code fragments of this CPU that go into the fat files (cmake/Fragment.cmake).
include(Fragment)
include(UserLibs)
lz_fragment(AppearanceLib "${CMAKE_SOURCE_DIR}/src/Appearance/Appearance.c")
lz_fragment(MemoryLib "${CMAKE_SOURCE_DIR}/src/UserLib/MemoryLib.c")
lz_fragment(ResourceLib "${CMAKE_SOURCE_DIR}/src/UserLib/ResourceLib.c" IMPORT ${LZ_RESOURCELIB_IMPORTS})

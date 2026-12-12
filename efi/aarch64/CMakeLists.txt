# The aarch64 UEFI loader, the EFI System Partition tree that holds it with the kernel, and the qemu target that boots that
# through the edk2 firmware. Part of the arm64 build (cmake --preset arm64). The aarch64-elf binutils cannot link a PE image,
# so the loader is linked as an ELF at base 0 and flattened with objcopy -O binary; crt0.S carries the PE header.
set(LAZARUS_AA64_FIRMWARE "/usr/share/edk2/aarch64/QEMU_EFI.fd" CACHE FILEPATH "edk2 aarch64 firmware (for the qemu target)")
set(LAZARUS_AA64_VARS "/usr/share/edk2/aarch64/QEMU_VARS.fd" CACHE FILEPATH "edk2 aarch64 variable store template (for the qemu target)")
set(LAZARUS_QEMU_DISPLAY "gtk" CACHE STRING "QEMU -display backend for the qemu target (none for a headless run)")
set(LAZARUS_QEMU_FLAGS "" CACHE STRING "Extra arguments for the qemu target")

add_executable(bootaa64 crt0.S bootaa64.c ../bootelf.c)
set_target_properties(bootaa64 PROPERTIES SUFFIX ".elf" LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/link.ld")
target_compile_options(bootaa64 PRIVATE
    $<$<COMPILE_LANGUAGE:C>:-std=gnu2x -Wall -Wextra -Werror -O2 -ffreestanding -fno-builtin -fno-stack-protector -fpie
        -mgeneral-regs-only -fshort-wchar -fno-asynchronous-unwind-tables>)
target_link_options(bootaa64 PRIVATE -nostdlib -nostartfiles -static -T "${CMAKE_CURRENT_SOURCE_DIR}/link.ld"
    -Wl,-z,norelro -Wl,-z,noexecstack -Wl,--no-warn-rwx-segments)
add_custom_command(TARGET bootaa64 POST_BUILD
    COMMAND "${CMAKE_OBJCOPY}" -O binary "$<TARGET_FILE:bootaa64>" "$<TARGET_FILE_DIR:bootaa64>/bootaa64.efi"
    COMMENT "bootaa64.efi")

# The ESP as a directory QEMU can present as a FAT drive: the loader at the removable-media path, and the kernel beside it.
set(AA64_ESP "${CMAKE_BINARY_DIR}/esp")
add_custom_target(esp
    COMMAND ${CMAKE_COMMAND} -E make_directory "${AA64_ESP}/EFI/BOOT"
    COMMAND ${CMAKE_COMMAND} -E copy "$<TARGET_FILE_DIR:bootaa64>/bootaa64.efi" "${AA64_ESP}/EFI/BOOT/BOOTAA64.EFI"
    COMMAND ${CMAKE_COMMAND} -E copy "$<TARGET_FILE:kernel8>" "${AA64_ESP}/kernel8.elf"
    DEPENDS bootaa64 kernel8 VERBATIM)

add_custom_target(qemu
    COMMAND ${CMAKE_COMMAND} -DVARS=${CMAKE_BINARY_DIR}/QEMU_VARS.fd -DTEMPLATE=${LAZARUS_AA64_VARS} -P "${CMAKE_SOURCE_DIR}/cmake/KeepFile.cmake"
    COMMAND qemu-system-aarch64 -M virt -cpu cortex-a53 -m 1G -device virtio-gpu-pci -serial stdio -display ${LAZARUS_QEMU_DISPLAY}
            -name LazarusOS ${LAZARUS_QEMU_FLAGS}
            -drive if=pflash,format=raw,readonly=on,file=${LAZARUS_AA64_FIRMWARE}
            -drive if=pflash,format=raw,file=${CMAKE_BINARY_DIR}/QEMU_VARS.fd
            -drive format=raw,if=virtio,file=fat:rw:${AA64_ESP}
    DEPENDS esp USES_TERMINAL VERBATIM COMMAND_EXPAND_LISTS)

# The riscv64 UEFI loader, the EFI System Partition tree that holds it with the kernel, and the qemu target that boots that
# through the edk2 firmware (on top of OpenSBI). Part of the riscv64 build (cmake --preset riscv64). The riscv64-elf binutils
# cannot link a PE image, so the loader is linked as an ELF at base 0 and flattened with objcopy -O binary; crt0.S carries the
# PE header.
set(LAZARUS_RV64_FIRMWARE "/usr/share/edk2/riscv64/RISCV_VIRT_CODE.fd" CACHE FILEPATH "edk2 riscv64 firmware (for the qemu target)")
set(LAZARUS_RV64_VARS "/usr/share/edk2/riscv64/RISCV_VIRT_VARS.fd" CACHE FILEPATH "edk2 riscv64 variable store template (for the qemu target)")

add_executable(bootrv64 crt0.S bootrv64.c ../bootelf.c)
set_target_properties(bootrv64 PROPERTIES SUFFIX ".elf" LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/link.ld")
target_compile_options(bootrv64 PRIVATE
    $<$<COMPILE_LANGUAGE:C>:-std=gnu2x -Wall -Wextra -Werror -O2 -ffreestanding -fno-builtin -fno-stack-protector -fpie
        -fshort-wchar -fno-asynchronous-unwind-tables>
    -mcmodel=medany -mno-relax)
target_link_options(bootrv64 PRIVATE -nostdlib -nostartfiles -static -T "${CMAKE_CURRENT_SOURCE_DIR}/link.ld"
    -Wl,-z,noexecstack -Wl,--no-warn-rwx-segments)
add_custom_command(TARGET bootrv64 POST_BUILD
    COMMAND "${CMAKE_OBJCOPY}" -O binary "$<TARGET_FILE:bootrv64>" "$<TARGET_FILE_DIR:bootrv64>/bootrv64.efi"
    COMMENT "bootrv64.efi")

# The ESP as a directory QEMU can present as a FAT drive: the loader at the removable-media path, and the kernel beside it.
set(RV64_ESP "${CMAKE_BINARY_DIR}/esp")
add_custom_target(esp
    COMMAND ${CMAKE_COMMAND} -E make_directory "${RV64_ESP}/EFI/BOOT"
    COMMAND ${CMAKE_COMMAND} -E copy "$<TARGET_FILE_DIR:bootrv64>/bootrv64.efi" "${RV64_ESP}/EFI/BOOT/BOOTRISCV64.EFI"
    COMMAND ${CMAKE_COMMAND} -E copy "$<TARGET_FILE:kernel_rv64>" "${RV64_ESP}/kernel_rv64.elf"
    DEPENDS bootrv64 kernel_rv64 VERBATIM)

add_custom_target(qemu
    COMMAND ${CMAKE_COMMAND} -DVARS=${CMAKE_BINARY_DIR}/RISCV_VIRT_VARS.fd -DTEMPLATE=${LAZARUS_RV64_VARS} -P "${CMAKE_SOURCE_DIR}/cmake/KeepFile.cmake"
    COMMAND qemu-system-riscv64 -M virt -m 1G -smp 1 -nographic -serial mon:stdio -name LazarusOS ${LAZARUS_QEMU_FLAGS}
            -drive if=pflash,format=raw,unit=0,readonly=on,file=${LAZARUS_RV64_FIRMWARE}
            -drive if=pflash,format=raw,unit=1,file=${CMAKE_BINARY_DIR}/RISCV_VIRT_VARS.fd
            -drive format=raw,if=none,id=esp,file=fat:rw:${RV64_ESP} -device virtio-blk-pci,drive=esp
    DEPENDS esp USES_TERMINAL VERBATIM COMMAND_EXPAND_LISTS)

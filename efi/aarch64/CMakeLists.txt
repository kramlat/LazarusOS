# The aarch64 UEFI loader. Part of the arm64 build (cmake --preset arm64); the fat image (top-level CMakeLists.txt)
# puts it on the EFI System Partition. The aarch64-elf binutils cannot link a PE image, so the loader is linked as an ELF at
# base 0 and flattened with objcopy -O binary; crt0.S carries the PE header.
add_executable(bootaa64 crt0.S bootaa64.c ../bootelf.c ${CMAKE_SOURCE_DIR}/src/FS/hfsplus/hfsplus.c)
set_target_properties(bootaa64 PROPERTIES SUFFIX ".elf" LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/link.ld")
target_compile_options(bootaa64 PRIVATE
    $<$<COMPILE_LANGUAGE:C>:-std=gnu2x -Wall -Wextra -Werror -O2 -ffreestanding -fno-builtin -fno-stack-protector -fpie
        -mgeneral-regs-only -fshort-wchar -fno-asynchronous-unwind-tables>)
target_include_directories(bootaa64 PRIVATE "${CMAKE_SOURCE_DIR}/include")
target_link_options(bootaa64 PRIVATE -nostdlib -nostartfiles -static -T "${CMAKE_CURRENT_SOURCE_DIR}/link.ld"
    -Wl,-z,norelro -Wl,-z,noexecstack -Wl,--no-warn-rwx-segments)
add_custom_command(TARGET bootaa64 POST_BUILD
    COMMAND "${CMAKE_OBJCOPY}" -O binary "$<TARGET_FILE:bootaa64>" "$<TARGET_FILE_DIR:bootaa64>/bootaa64.efi"
    COMMENT "bootaa64.efi")

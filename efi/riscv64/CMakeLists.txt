# The riscv64 UEFI loader. Part of the riscv64 build (cmake --preset riscv64); the fat image (top-level CMakeLists.txt)
# puts it on the EFI System Partition. The riscv64-elf binutils cannot link a PE image, so the loader is linked as an ELF at
# base 0 and flattened with objcopy -O binary; crt0.S carries the PE header.
add_executable(bootrv64 crt0.S bootrv64.c ../bootelf.c ${CMAKE_SOURCE_DIR}/src/FS/hfsplus/hfsplus.c)
set_target_properties(bootrv64 PROPERTIES SUFFIX ".elf" LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/link.ld")
target_compile_options(bootrv64 PRIVATE
    $<$<COMPILE_LANGUAGE:C>:-std=gnu2x -Wall -Wextra -Werror -O2 -ffreestanding -fno-builtin -fno-stack-protector -fpie
        -fshort-wchar -fno-asynchronous-unwind-tables>
    -mcmodel=medany -mno-relax)
target_include_directories(bootrv64 PRIVATE "${CMAKE_SOURCE_DIR}/include")
target_link_options(bootrv64 PRIVATE -nostdlib -nostartfiles -static -T "${CMAKE_CURRENT_SOURCE_DIR}/link.ld"
    -Wl,-z,noexecstack -Wl,--no-warn-rwx-segments)
add_custom_command(TARGET bootrv64 POST_BUILD
    COMMAND "${CMAKE_OBJCOPY}" -O binary "$<TARGET_FILE:bootrv64>" "$<TARGET_FILE_DIR:bootrv64>/bootrv64.efi"
    COMMENT "bootrv64.efi")

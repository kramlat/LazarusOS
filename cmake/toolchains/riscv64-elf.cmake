# Freestanding riscv64 ELF cross toolchain (see elf-common.cmake).
set(LAZARUS_TRIPLE riscv64-elf)
set(CMAKE_SYSTEM_PROCESSOR riscv64)
include("${CMAKE_CURRENT_LIST_DIR}/elf-common.cmake")

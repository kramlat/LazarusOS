# Freestanding aarch64 ELF cross toolchain (see elf-common.cmake).
set(LAZARUS_TRIPLE aarch64-elf)
set(CMAKE_SYSTEM_PROCESSOR aarch64)
include("${CMAKE_CURRENT_LIST_DIR}/elf-common.cmake")

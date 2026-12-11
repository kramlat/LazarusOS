# Freestanding x86_64 ELF cross toolchain (see elf-common.cmake).
set(LAZARUS_TRIPLE x86_64-elf)
set(CMAKE_SYSTEM_PROCESSOR x86_64)
include("${CMAKE_CURRENT_LIST_DIR}/elf-common.cmake")

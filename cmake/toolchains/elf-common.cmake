# Shared by the per-architecture toolchain files: the freestanding ELF cross toolchains that
# scripts/build_cross_toolchains.sh installs.  Include after setting LAZARUS_TRIPLE and CMAKE_SYSTEM_PROCESSOR.
#
# Toolchains live in LAZARUS_CROSS_ROOT/current (default /usr/cross/current).  Override with
# -DLAZARUS_CROSS_ROOT=/usr/cross/16.2.1-d564253eb6c8 to pin an exact version.
set(CMAKE_SYSTEM_NAME Generic)

if(NOT DEFINED LAZARUS_CROSS_ROOT)
    set(LAZARUS_CROSS_ROOT "/usr/cross/current")
endif()
set(_bin "${LAZARUS_CROSS_ROOT}/bin")

set(CMAKE_C_COMPILER   "${_bin}/${LAZARUS_TRIPLE}-gcc")
set(CMAKE_ASM_COMPILER "${_bin}/${LAZARUS_TRIPLE}-gcc")
set(CMAKE_AR           "${_bin}/${LAZARUS_TRIPLE}-ar"      CACHE FILEPATH "")
set(CMAKE_RANLIB       "${_bin}/${LAZARUS_TRIPLE}-ranlib"  CACHE FILEPATH "")
set(CMAKE_NM           "${_bin}/${LAZARUS_TRIPLE}-nm"      CACHE FILEPATH "")
set(CMAKE_OBJCOPY      "${_bin}/${LAZARUS_TRIPLE}-objcopy" CACHE FILEPATH "")
set(CMAKE_OBJDUMP      "${_bin}/${LAZARUS_TRIPLE}-objdump" CACHE FILEPATH "")
set(CMAKE_STRIP        "${_bin}/${LAZARUS_TRIPLE}-strip"   CACHE FILEPATH "")
set(CMAKE_LINKER       "${_bin}/${LAZARUS_TRIPLE}-ld"      CACHE FILEPATH "")

# There is no libc and no runtime to link a test program against: only compile.
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)

# Never pick up host libraries or headers.
set(CMAKE_FIND_ROOT_PATH "${LAZARUS_CROSS_ROOT}")
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)

# The ring-3 programs are ELF shared objects (turned into PEFs afterwards), so CMake must keep treating shared
# libraries as buildable even though the generic target OS has no dynamic linking of its own.  CMake switches that
# off after reading a toolchain file, so the override runs from the post-project() hook.
set(CMAKE_SHARED_LIBRARY_CREATE_C_FLAGS "-shared")
set(CMAKE_PROJECT_INCLUDE "${CMAKE_CURRENT_LIST_DIR}/elf-after-project.cmake")

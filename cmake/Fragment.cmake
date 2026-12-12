# Code fragments for the other CPUs. The aarch64 and riscv64 builds (src/Platform/<cpu>) use this to make a fragment of a library
# the x86_64 build also makes: lz_fragment(<name> <source>) links <source> as a position-independent shared object with the cross
# toolchain and turns it into a PEF64 fragment, ${CMAKE_BINARY_DIR}/lib/<name>.pef (target <name>_pef). The top-level build
# merges the fragments of all CPUs into one fat file (scripts/mkfatpef.pl). The x86_64 counterpart is lz_pef in CMakeLists.txt.
include(Warnings)
find_program(PERL perl REQUIRED)

# The shared-object link needs a linker that does -shared. Embedded riscv*-elf binutils turn that off unless
# scripts/build_cross_toolchains.sh patched it in; until the toolchain is rebuilt with the patch, lld links the fragment.
set(LZ_FRAGMENT_LINKER "")
file(WRITE "${CMAKE_BINARY_DIR}/probe_shared.c" "int lz_probe(void) { return 0; }\n")
execute_process(COMMAND "${CMAKE_C_COMPILER}" -nostdlib -fPIC -Wl,-shared "${CMAKE_BINARY_DIR}/probe_shared.c" -o "${CMAKE_BINARY_DIR}/probe_shared.so"
                RESULT_VARIABLE lz_probe_rc OUTPUT_QUIET ERROR_QUIET)
if(NOT lz_probe_rc EQUAL 0)
    find_program(LZ_LLD ld.lld)
    if(NOT LZ_LLD)
        message(FATAL_ERROR "${CMAKE_C_COMPILER} cannot link shared objects and ld.lld is not installed: rebuild the toolchain with scripts/build_cross_toolchains.sh")
    endif()
    message(STATUS "the cross linker has no -shared: fragments are linked with lld (rebuild the toolchain with scripts/build_cross_toolchains.sh to use its own ld)")
    set(LZ_FRAGMENT_LINKER -fuse-ld=lld)
endif()

function(lz_fragment name source)
    cmake_parse_arguments(F "" "" "IMPORT" ${ARGN})
    set(import_args)
    foreach(i IN LISTS F_IMPORT)
        list(APPEND import_args --import ${i})
    endforeach()
    add_library(${name}_so SHARED "${source}")
    set_target_properties(${name}_so PROPERTIES OUTPUT_NAME ${name} PREFIX "" NO_SONAME ON
        LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib" POSITION_INDEPENDENT_CODE ON)
    target_include_directories(${name}_so PRIVATE "${CMAKE_SOURCE_DIR}/include" "${CMAKE_SOURCE_DIR}/src")
    target_compile_definitions(${name}_so PRIVATE TOOLBOX_ROM=1)
    target_compile_options(${name}_so PRIVATE
        $<$<COMPILE_LANGUAGE:C>:-std=c2x -ffreestanding -fno-builtin -fno-stack-protector -fPIC -fno-plt -O1 -fno-inline
            -fno-optimize-sibling-calls -fno-common -U_FORTIFY_SOURCE -fno-delete-null-pointer-checks ${LZ_WARNINGS}>
        -Wa,--noexecstack)
    target_link_options(${name}_so PRIVATE ${LZ_FRAGMENT_LINKER} -nostdlib -Wl,-shared -Wl,-z,separate-code -Wl,-z,max-page-size=4096
        -Wl,-z,norelro -Wl,-Bsymbolic -Wl,-z,now)
    add_custom_command(OUTPUT "${CMAKE_BINARY_DIR}/lib/${name}.pef"
        COMMAND ${PERL} "${CMAKE_SOURCE_DIR}/scripts/elf2pef.pl" --import-lib InterfaceLib ${import_args} --name ${name} "$<TARGET_FILE:${name}_so>" "${CMAKE_BINARY_DIR}/lib/${name}.pef"
        DEPENDS ${name}_so "${CMAKE_SOURCE_DIR}/scripts/elf2pef.pl" WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" VERBATIM)
    add_custom_target(${name}_pef DEPENDS "${CMAKE_BINARY_DIR}/lib/${name}.pef")
endfunction()

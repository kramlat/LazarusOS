# LazarusOS build.
#
#   cmake --preset default && cmake --build --preset default     # the bootable disk image: build/default/disk.img
#   cmake --build --preset default --target qemu                  # build it and boot it in QEMU with OVMF
#
# The pieces, in build order: the Toolbox ROM (a flat image), the kernel (linked against the ROM's exported symbols), the
# ring-3 programs (PEF fragments), the UEFI loader (cross-built with mingw), and the HFS+ disk image that holds them all.
cmake_minimum_required(VERSION 3.20)
project(LazarusOS LANGUAGES C ASM)
list(APPEND CMAKE_MODULE_PATH "${CMAKE_SOURCE_DIR}/cmake")

# The aarch64 and riscv64 kernels are separate trees, each with its own build (presets "arm64" and "riscv64"); they share none of the x86_64 pieces below.
set(LAZARUS_TARGET "x86_64" CACHE STRING "Which kernel to build: x86_64, arm64 or riscv64")
set_property(CACHE LAZARUS_TARGET PROPERTY STRINGS x86_64 arm64 riscv64)
if(LAZARUS_TARGET STREQUAL "arm64" OR LAZARUS_TARGET STREQUAL "riscv64")
    add_subdirectory(src/Platform/${LAZARUS_TARGET})
    return()
endif()

include(Sources)

# ---- options -------------------------------------------------------------------------------------------------------------
set(LAZARUS_OPT_LEVEL 1 CACHE STRING "Optimization level (0-3)")
option(LAZARUS_DEBUG_SYMBOLS "Include debug symbols" ON)
set(LAZARUS_BEZEL_STYLE "rounded" CACHE STRING "Display bezel: rounded, flat or auto")
set_property(CACHE LAZARUS_BEZEL_STYLE PROPERTY STRINGS rounded flat auto)
set(LAZARUS_LOCALES "" CACHE STRING "Extra languages, as a list: fr;de;ja ...")
option(LAZARUS_CTRL_SMOKE_TEST "Control Manager smoke test" OFF)
option(LAZARUS_LIST_SMOKE_TEST "List Manager smoke test" OFF)
option(LAZARUS_ALERT_SMOKE_TEST "Alert dialog smoke test" OFF)
option(LAZARUS_SPEECH_SMOKE_TEST "Speech Manager smoke test" OFF)
option(LAZARUS_SEED_HELLO "Seed the HelloWin test application into Applications" OFF)
option(LAZARUS_SEGLOADER_TEST_BOOT "Boot into the segment loader test harness" OFF)
option(LAZARUS_FAT "Build the aarch64 and riscv64 kernels and loaders too and put them in the image (needs those cross toolchains)" ON)
set(LAZARUS_OVMF_CODE "/usr/share/edk2/x64/OVMF_CODE.4m.fd" CACHE FILEPATH "OVMF firmware code (for the qemu target)")
set(LAZARUS_OVMF_VARS "/usr/share/edk2/x64/OVMF_VARS.4m.fd" CACHE FILEPATH "OVMF variable store template (for the qemu target)")
set(LAZARUS_QEMU_FLAGS "" CACHE STRING "Extra arguments for the qemu target")

set(LAZARUS_ALL_LOCALES en fr de es ja zh ko ru uk pl cs sq bg hr da nl et fi el hu is it lv lt mk me no pt ro sk sl sv tr hi tw ar bn ur)

find_program(PERL perl REQUIRED)
find_program(PYTHON3 python3 REQUIRED)
find_program(MAGICK NAMES magick convert REQUIRED)
find_program(RSVG rsvg-convert REQUIRED)
find_program(MINGW_GCC x86_64-w64-mingw32-gcc REQUIRED)
find_program(GLSLC glslc REQUIRED)        # shaderc: QuickDraw's Vulkan shaders (src/QuickDraw/shaders) are compiled to SPIR-V at build time
set(CMAKE_SHARED_LIBRARY_LINK_C_FLAGS "")   # no -rdynamic on the kernel
# nm and objcopy come with the compiler: the cross binutils under a toolchain file, the host ones without.
set(NM "${CMAKE_NM}")
set(OBJCOPY "${CMAKE_OBJCOPY}")

set(GEN "${CMAKE_BINARY_DIR}/gen")
file(MAKE_DIRECTORY "${GEN}" "${CMAKE_BINARY_DIR}/lib")

# ---- compiler flags ------------------------------------------------------------------------------------------------------
include(Warnings)   # LZ_WARNINGS: the build quality gate (the "Beerus Policy" in CLAUDE.md)

set(LZ_COMMON_C_FLAGS
    -std=c2x -ffreestanding -fno-builtin -fno-stack-protector -nostdlib
    ${LZ_WARNINGS}
    -O${LAZARUS_OPT_LEVEL} -fno-inline -fno-optimize-sibling-calls
    -U_FORTIFY_SOURCE -fno-common -fno-delete-null-pointer-checks -m64 -march=x86-64 -mtune=generic -mno-red-zone
    -Wa,--noexecstack)   # no code runs from the stack; a bare-metal cross gcc does not emit that marker itself
if(LAZARUS_DEBUG_SYMBOLS)
    list(APPEND LZ_COMMON_C_FLAGS -g)
endif()

set(LZ_DEFINES
    SYS71_PROVIDE_FINDER_TOOLBOX=1 _FORTIFY_SOURCE=0 X86_64
    DEFAULT_GESTALT_MACHINE_TYPE=0 EXPANDMEM_FULL_IMPL=1
    ENABLE_RESOURCES=1 ENABLE_FILEMGR_EXTRA=1 ENABLE_PROCESS_COOP=1 MODERN_INPUT_ONLY=1
    ENABLE_GESTALT=1 ENABLE_SCRAP=1 SCRAP_SELFTEST=1 DEBUG_DOUBLECLICK=1 ENABLE_LIST=1
    ENABLE_EXTENSIONS=1 ENABLE_SPEECH=1 ENABLE_NOTIFICATION=1)
if(LAZARUS_BEZEL_STYLE STREQUAL "rounded")
    list(APPEND LZ_DEFINES DEFAULT_BEZEL_STYLE=1)
elseif(LAZARUS_BEZEL_STYLE STREQUAL "flat")
    list(APPEND LZ_DEFINES DEFAULT_BEZEL_STYLE=2)
else()
    list(APPEND LZ_DEFINES DEFAULT_BEZEL_STYLE=0)
endif()
foreach(opt CTRL_SMOKE_TEST LIST_SMOKE_TEST ALERT_SMOKE_TEST SPEECH_SMOKE_TEST SEGLOADER_TEST_BOOT)
    if(LAZARUS_${opt})
        list(APPEND LZ_DEFINES ${opt}=1)
    endif()
endforeach()
if(LAZARUS_SEED_HELLO)
    list(APPEND LZ_DEFINES SEED_HELLO=1)
endif()
foreach(loc IN LISTS LAZARUS_LOCALES)
    if(NOT loc IN_LIST LAZARUS_ALL_LOCALES)
        message(FATAL_ERROR "LAZARUS_LOCALES: unknown language '${loc}'")
    endif()
    list(APPEND LZ_DEFINES LOCALE_${loc}=1)
endforeach()

set(LZ_INCLUDES "${CMAKE_SOURCE_DIR}/include" "${CMAKE_SOURCE_DIR}/src")
set(LZ_KERNEL_C_FLAGS ${LZ_COMMON_C_FLAGS} -fno-pic -fno-pie -mcmodel=kernel)

# Assembly: preprocessed by the compiler driver; .incbin finds generated blobs through the build directory.
set(CMAKE_ASM_FLAGS "")
set(LZ_ASM_INCLUDES "${CMAKE_BINARY_DIR}" "${CMAKE_SOURCE_DIR}")
# .incbin paths are resolved by the assembler itself. The distro gcc forwards -I to it; a plain GNU cross gcc does not, so
# hand the assembler its search path explicitly.
foreach(d IN LISTS LZ_ASM_INCLUDES)
    add_compile_options("$<$<COMPILE_LANGUAGE:ASM>:-Wa,-I,${d}>")
endforeach()
add_compile_options("$<$<COMPILE_LANGUAGE:ASM>:-Wa,--noexecstack>")   # as for the C objects: no code runs from the stack

# Compiles <target>'s sources with the kernel's flags. C only: the assembler gets includes but not the warning set.
function(lz_kernel_flags target)
    target_include_directories(${target} PRIVATE ${LZ_INCLUDES} ${LZ_ASM_INCLUDES})
    target_compile_definitions(${target} PRIVATE ${LZ_DEFINES})
    foreach(flag IN LISTS LZ_KERNEL_C_FLAGS)
        target_compile_options(${target} PRIVATE "$<$<COMPILE_LANGUAGE:C>:${flag}>")
    endforeach()
endfunction()

# ---- generated resources -------------------------------------------------------------------------------------------------
# Patterns.rsrc and the string tables, embedded as C arrays.
add_custom_command(OUTPUT "${GEN}/Patterns.rsrc"
    COMMAND ${PYTHON3} gen_rsrc.py patterns.json resources/patterns_authentic_color.json "${GEN}/Patterns.rsrc"
    DEPENDS patterns.json resources/patterns_authentic_color.json gen_rsrc.py
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" VERBATIM)
add_custom_command(OUTPUT "${GEN}/patterns_rsrc.c"
    COMMAND ${PERL} scripts/bin2c.pl "${GEN}/Patterns.rsrc" "${GEN}/patterns_rsrc.c" patterns_rsrc
    DEPENDS "${GEN}/Patterns.rsrc" scripts/bin2c.pl
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" VERBATIM)

set(LZ_STRING_SOURCES)
set(LZ_STRING_RSRC)
foreach(loc en ${LAZARUS_LOCALES})
    add_custom_command(OUTPUT "${GEN}/Strings_${loc}.rsrc"
        COMMAND ${PYTHON3} gen_rsrc.py resources/strings/${loc}.json "${GEN}/Strings_${loc}.rsrc"
        DEPENDS resources/strings/${loc}.json gen_rsrc.py
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" VERBATIM)
    add_custom_command(OUTPUT "${GEN}/strings_${loc}_rsrc.c"
        COMMAND ${PERL} scripts/bin2c.pl "${GEN}/Strings_${loc}.rsrc" "${GEN}/strings_${loc}_rsrc.c" strings_${loc}_rsrc
        DEPENDS "${GEN}/Strings_${loc}.rsrc" scripts/bin2c.pl
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" VERBATIM)
    list(APPEND LZ_STRING_SOURCES "${GEN}/strings_${loc}_rsrc.c")
endforeach()

# ---- ring-3 programs -----------------------------------------------------------------------------------------------------
# Each is a position-independent shared object turned into an LO64 PEF by scripts/elf2pef.pl; its calls into the toolkit are
# imports from InterfaceLib. lz_pef(<name> <source> [DEPENDS files...]) defines target <name>_pef and ${CMAKE_BINARY_DIR}/lib/<name>.pef.
# SYSTEM: a fragment the kernel loads and runs in the system itself (a code INIT): built as the kernel is (no red zone - an interrupt
# lands on the same stack), with the generated headers in reach. IMPORT_LIB: the library its undefined symbols come from (InterfaceLib).
set(LZ_RING3_C_FLAGS ${LZ_COMMON_C_FLAGS} -fPIC -fno-plt)
function(lz_pef name source)
    cmake_parse_arguments(P "SYSTEM" "IMPORT_LIB" "DEPENDS;IMPORT" ${ARGN})
    if(NOT P_IMPORT_LIB)
        set(P_IMPORT_LIB InterfaceLib)
    endif()
    add_library(${name}_so SHARED "${source}")
    set_target_properties(${name}_so PROPERTIES OUTPUT_NAME ${name} PREFIX "" NO_SONAME ON
        LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib" POSITION_INDEPENDENT_CODE ON)
    target_include_directories(${name}_so PRIVATE ${LZ_INCLUDES})
    target_compile_definitions(${name}_so PRIVATE ${LZ_DEFINES} TOOLBOX_ROM=1)
    foreach(flag IN LISTS LZ_RING3_C_FLAGS)
        target_compile_options(${name}_so PRIVATE "$<$<COMPILE_LANGUAGE:C>:${flag}>")
    endforeach()
    if(P_SYSTEM)
        target_compile_options(${name}_so PRIVATE "$<$<COMPILE_LANGUAGE:C>:-mno-red-zone>")
        target_include_directories(${name}_so PRIVATE "${CMAKE_BINARY_DIR}")
    endif()
    # -Wl,-shared: a bare-metal cross gcc ignores -shared itself, so tell the linker directly.
    target_link_options(${name}_so PRIVATE -nostdlib -Wl,-shared -Wl,-z,separate-code -Wl,-z,max-page-size=4096 -Wl,-z,norelro -Wl,-Bsymbolic -Wl,-z,now)
    set(deps)
    foreach(d IN LISTS P_DEPENDS)
        list(APPEND deps "${CMAKE_SOURCE_DIR}/${d}")
    endforeach()
    set_source_files_properties("${source}" PROPERTIES OBJECT_DEPENDS "${deps}")
    set(import_args)
    foreach(i IN LISTS P_IMPORT)
        list(APPEND import_args --import ${i})
    endforeach()
    add_custom_command(OUTPUT "${CMAKE_BINARY_DIR}/lib/${name}.pef"
        COMMAND ${PERL} scripts/elf2pef.pl --import-lib ${P_IMPORT_LIB} ${import_args} --name ${name}
                "$<TARGET_FILE:${name}_so>" "${CMAKE_BINARY_DIR}/lib/${name}.pef"
        DEPENDS ${name}_so scripts/elf2pef.pl
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" VERBATIM)
    add_custom_target(${name}_pef DEPENDS "${CMAKE_BINARY_DIR}/lib/${name}.pef")
endfunction()

set(LZ_USER_API include/Platform/UserAPI.h include/Platform/UserResourceManager.h)
lz_pef(UserHello tests/user/userhello.c)
lz_pef(SimpleText src/Apps/SimpleText/simpletext_app.c DEPENDS ${LZ_USER_API})
lz_pef(MacPaint src/Apps/MacPaint/macpaint_app.c DEPENDS ${LZ_USER_API})
lz_pef(ResEdit "src/Apps/ResEdit/resedit_app.c;src/Apps/ResEdit/tmpl_engine.c;src/Apps/ResEdit/picker.c" DEPENDS ${LZ_USER_API} src/Apps/ResEdit/tmpl_engine.h src/Apps/ResEdit/picker.h)
lz_pef(Scrapbook src/Apps/Scrapbook/scrapbook_app.c DEPENDS ${LZ_USER_API})
lz_pef(Login src/Apps/Login/login_app.c DEPENDS ${LZ_USER_API})
lz_pef(Jigsaw src/Apps/JigsawPuzzle/jigsaw_app.c DEPENDS ${LZ_USER_API})
lz_pef(GeneralControls src/Apps/GeneralControls/general_controls_app.c DEPENDS ${LZ_USER_API} include/ControlPanels/GeneralControls.h include/ControlPanels/SystemSettings.h)
lz_pef(MousePanel src/Apps/Mouse/mouse_app.c DEPENDS ${LZ_USER_API} include/ControlPanels/SystemSettings.h)
lz_pef(KeyboardPanel src/Apps/Keyboard/keyboard_app.c DEPENDS ${LZ_USER_API} include/ControlPanels/SystemSettings.h)
lz_pef(DateTimePanel src/Apps/DateTime/datetime_app.c DEPENDS ${LZ_USER_API} include/ControlPanels/SystemSettings.h)
lz_pef(DiskFirstAid src/Apps/DiskFirstAid/dfa_app.c DEPENDS ${LZ_USER_API})
lz_pef(LabelsPanel src/Apps/Labels/labels_app.c DEPENDS ${LZ_USER_API})
lz_pef(AppleMenuOptionsPanel src/Apps/AppleMenuOptions/amo_app.c DEPENDS ${LZ_USER_API})
if(LAZARUS_SEED_HELLO)
    lz_pef(HelloWin tests/user/hellowin.c)
endif()
# The Appearance Manager as a shared library file (System Folder:Extensions), made from the same source the ROM builds.
lz_pef(AppearanceLib src/Appearance/Appearance.c DEPENDS include/Appearance/Appearance.h)
# The Memory Manager and the Resource Manager for ring 3: shared libraries too. ResourceLib imports its handles from MemoryLib.
include(UserLibs)
lz_pef(MemoryLib src/UserLib/MemoryLib.c)
lz_pef(ResourceLib src/UserLib/ResourceLib.c IMPORT ${LZ_RESOURCELIB_IMPORTS})
lz_pef(POSIXLib src/UserLib/POSIXLib.c IMPORT ${LZ_POSIXLIB_IMPORTS})
lz_pef(CarbonLib src/UserLib/CarbonLib.c IMPORT strlen=POSIXLib memcpy=POSIXLib DEPENDS include/UserLib/CarbonLib.h include/Platform/UserAPI.h)
# a loop the compiler would turn into a call to memcpy or memset is the library's own memcpy or memset
set_source_files_properties(src/UserLib/POSIXLib.c PROPERTIES COMPILE_OPTIONS "-fno-tree-loop-distribute-patterns;-fno-builtin")
lz_pef(LibTest tests/user/libtest.c IMPORT ${LZ_USERLIB_IMPORTS} ${LZ_POSIXLIB_USES} ${LZ_CARBONLIB_USES})

# An application's resource fork (icons and bundle): copied from src/Apps/<dir>/resources/<file>, or empty when it is absent.
# Its resource fork also carries the program's 'cfrg' (scripts/addcfrg.pl), as a classic PEF application has: the code itself is the data fork, lib/<pef>.pef.
function(lz_app_cfrg out base pef creator title)
    add_custom_command(OUTPUT "${CMAKE_BINARY_DIR}/${out}"
        COMMAND ${PERL} scripts/addcfrg.pl "${CMAKE_BINARY_DIR}/${out}" "${CMAKE_BINARY_DIR}/${base}" "${CMAKE_BINARY_DIR}/lib/${pef}.pef" ${pef} ${creator} "${title}"
        DEPENDS "${CMAKE_BINARY_DIR}/${base}" "${CMAKE_BINARY_DIR}/lib/${pef}.pef" scripts/addcfrg.pl scripts/mkfatpef.pl scripts/mkrsrc.pl
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" VERBATIM)
endfunction()
function(lz_app_rsrc out dir file pef creator title)
    set(src "${CMAKE_SOURCE_DIR}/src/Apps/${dir}/resources/${file}")
    if(EXISTS "${src}")
        add_custom_command(OUTPUT "${CMAKE_BINARY_DIR}/${out}.base"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different "${src}" "${CMAKE_BINARY_DIR}/${out}.base"
            DEPENDS "${src}" VERBATIM)
    else()
        add_custom_command(OUTPUT "${CMAKE_BINARY_DIR}/${out}.base"
            COMMAND ${CMAKE_COMMAND} -E touch "${CMAKE_BINARY_DIR}/${out}.base" VERBATIM)
    endif()
    lz_app_cfrg(${out} ${out}.base ${pef} ${creator} "${title}")
endfunction()
lz_app_rsrc(SimpleText.rsrc SimpleText SimpleText.icons.rsrc SimpleText ttxt "SimpleText")
lz_app_rsrc(MacPaint.rsrc MacPaint MacPaint.icons.rsrc MacPaint MPNT "MacPaint")
lz_app_rsrc(ResEdit.rsrc ResEdit ResEdit.icons.rsrc ResEdit RSED "ResEdit")
lz_app_rsrc(Scrapbook.rsrc Scrapbook Scrapbook.icons.rsrc Scrapbook movr "Scrapbook")
add_custom_command(OUTPUT "${CMAKE_BINARY_DIR}/Login.rsrc.base"
    COMMAND ${PERL} scripts/mklogin_rsrc.pl "${CMAKE_BINARY_DIR}/Login.rsrc.base"
    DEPENDS scripts/mklogin_rsrc.pl scripts/mkrsrc.pl WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" VERBATIM)
lz_app_cfrg(Login.rsrc Login.rsrc.base Login FNDR "Login")
add_custom_command(OUTPUT "${CMAKE_BINARY_DIR}/Jigsaw.rsrc.base"
    COMMAND ${PERL} scripts/mkjigsaw.pl "${CMAKE_BINARY_DIR}/Jigsaw.rsrc.base" src/Apps/JigsawPuzzle/resources/JigsawPuzzle.icons.rsrc
    DEPENDS scripts/mkjigsaw.pl scripts/mkrsrc.pl src/Apps/JigsawPuzzle/resources/JigsawPuzzle.icons.rsrc
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" VERBATIM)
lz_app_cfrg(Jigsaw.rsrc Jigsaw.rsrc.base Jigsaw jigz "Jigsaw Puzzle")
lz_app_rsrc(GeneralControls.rsrc GeneralControls GeneralControls.icons.rsrc GeneralControls misc "General Controls")
lz_app_rsrc(MousePanel.rsrc Mouse Mouse.icons.rsrc MousePanel mous "Mouse")
lz_app_rsrc(KeyboardPanel.rsrc Keyboard Keyboard.icons.rsrc KeyboardPanel kycp "Keyboard")
lz_app_rsrc(DateTimePanel.rsrc DateTime DateTime.icons.rsrc DateTimePanel dtcp "Date & Time")
lz_app_rsrc(DiskFirstAid.rsrc DiskFirstAid DiskFirstAid.icons.rsrc DiskFirstAid dfas "Disk First Aid")
lz_app_rsrc(LabelsPanel.rsrc Labels Labels.icons.rsrc LabelsPanel labl "Labels")
lz_app_rsrc(AppleMenuOptionsPanel.rsrc AppleMenuOptions AppleMenuOptions.icons.rsrc AppleMenuOptionsPanel amop "Apple Menu Options")
# The libraries whose code is a resource: System Folder:Extensions:<name>, an empty data fork and this resource fork (scripts/addcfrg.pl --lib).
foreach(lib POSIXLib CarbonLib)
    add_custom_command(OUTPUT "${GEN}/${lib}.rsrc"
        COMMAND ${PERL} scripts/addcfrg.pl --lib "${GEN}/${lib}.rsrc" /dev/null "${CMAKE_BINARY_DIR}/lib/${lib}.pef" ${lib}
        DEPENDS "${CMAKE_BINARY_DIR}/lib/${lib}.pef" scripts/addcfrg.pl scripts/mkfatpef.pl scripts/mkrsrc.pl
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" VERBATIM)
endforeach()
file(GLOB LZ_SCRAPBOOK_PNG CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/resources/scrapbook/*.png")
add_custom_command(OUTPUT "${CMAKE_BINARY_DIR}/ScrapbookFile.rsrc"
    COMMAND ${PERL} scripts/mkscrapbook.pl "${CMAKE_BINARY_DIR}/ScrapbookFile.rsrc"
    DEPENDS scripts/mkscrapbook.pl scripts/mkpict.pl scripts/mkrsrc.pl ${LZ_SCRAPBOOK_PNG} resources/branding/lazarusos_logo.png
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" VERBATIM)
# The applications are files on the volume (Applications, Apple Menu Items), built into the disk image: none is part of the kernel.
set(LZ_APP_FILES
    "${CMAKE_BINARY_DIR}/SimpleText.rsrc" "${CMAKE_BINARY_DIR}/MacPaint.rsrc" "${CMAKE_BINARY_DIR}/ResEdit.rsrc" "${CMAKE_BINARY_DIR}/Scrapbook.rsrc"
    "${CMAKE_BINARY_DIR}/Jigsaw.rsrc" "${CMAKE_BINARY_DIR}/ScrapbookFile.rsrc" "${CMAKE_BINARY_DIR}/Login.rsrc" "${CMAKE_BINARY_DIR}/GeneralControls.rsrc" "${CMAKE_BINARY_DIR}/MousePanel.rsrc" "${CMAKE_BINARY_DIR}/KeyboardPanel.rsrc" "${CMAKE_BINARY_DIR}/DateTimePanel.rsrc" "${CMAKE_BINARY_DIR}/DiskFirstAid.rsrc" "${CMAKE_BINARY_DIR}/LabelsPanel.rsrc" "${CMAKE_BINARY_DIR}/AppleMenuOptionsPanel.rsrc"
    "${CMAKE_BINARY_DIR}/lib/GeneralControls.pef" "${CMAKE_BINARY_DIR}/lib/MousePanel.pef" "${CMAKE_BINARY_DIR}/lib/KeyboardPanel.pef" "${CMAKE_BINARY_DIR}/lib/DateTimePanel.pef" "${CMAKE_BINARY_DIR}/lib/DiskFirstAid.pef" "${CMAKE_BINARY_DIR}/lib/LabelsPanel.pef" "${CMAKE_BINARY_DIR}/lib/AppleMenuOptionsPanel.pef" "${CMAKE_BINARY_DIR}/lib/SimpleText.pef" "${CMAKE_BINARY_DIR}/lib/MacPaint.pef" "${CMAKE_BINARY_DIR}/lib/ResEdit.pef"
    "${CMAKE_BINARY_DIR}/lib/Scrapbook.pef" "${CMAKE_BINARY_DIR}/lib/Jigsaw.pef" "${CMAKE_BINARY_DIR}/lib/Login.pef")
set_source_files_properties(src/Platform/x86_64/libtest_blob.S PROPERTIES OBJECT_DEPENDS "${CMAKE_BINARY_DIR}/lib/LibTest.pef")
set_source_files_properties(src/Platform/x86_64/userhello_blob.S PROPERTIES OBJECT_DEPENDS "${CMAKE_BINARY_DIR}/lib/UserHello.pef")

# ---- the Toolbox ROM -----------------------------------------------------------------------------------------------------
# QuickDraw, the Font Manager and the Window Manager are large and share data with the kernel, so the kernel links against the
# ROM's own symbols (the ROM sits at a fixed address, as a classic ROM did). The rest of the ROM is reached through a table.
add_custom_command(OUTPUT "${GEN}/unifont.bin"
    COMMAND ${PERL} scripts/gen_unifont.pl resources/fonts/unifont-18.0.02-bmp.hex "${GEN}/unifont.bin"
    DEPENDS resources/fonts/unifont-18.0.02-bmp.hex scripts/gen_unifont.pl
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" VERBATIM)
set_source_files_properties(rom/unifont_blob.S PROPERTIES OBJECT_DEPENDS "${GEN}/unifont.bin")
file(GLOB LZ_TTF CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/resources/fonts/ttf/*.ttf")
set_source_files_properties(rom/fonts_blob.S PROPERTIES OBJECT_DEPENDS "${LZ_TTF}")

# QuickDraw's shaders: GLSL -> SPIR-V (glslc) -> headers of word arrays (spv2h.pl). The brushes are QuickDraw's own (QDVulkan.c); the
# compositor's layer shaders belong to the Compositing Extension. The Vulkan self-test runs both.
set(QD_SHADER_DIR "${CMAKE_SOURCE_DIR}/src/QuickDraw/shaders")
foreach(shader brush composite)
    foreach(stage vert frag)
        add_custom_command(OUTPUT "${GEN}/${shader}.${stage}.spv"
            COMMAND ${GLSLC} -O --target-env=vulkan1.0 -I "${QD_SHADER_DIR}" "${QD_SHADER_DIR}/${shader}.${stage}" -o "${GEN}/${shader}.${stage}.spv"
            DEPENDS "${QD_SHADER_DIR}/${shader}.${stage}" "${QD_SHADER_DIR}/${shader}.glsl" VERBATIM)
    endforeach()
endforeach()
add_custom_command(OUTPUT "${GEN}/qd_brush_spv.h"
    COMMAND ${PERL} scripts/spv2h.pl "${GEN}/qd_brush_spv.h" "kQDBrushVert=${GEN}/brush.vert.spv" "kQDBrushFrag=${GEN}/brush.frag.spv"
    DEPENDS "${GEN}/brush.vert.spv" "${GEN}/brush.frag.spv" scripts/spv2h.pl
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" VERBATIM)
add_custom_command(OUTPUT "${GEN}/qd_composite_spv.h"
    COMMAND ${PERL} scripts/spv2h.pl "${GEN}/qd_composite_spv.h" "kQDCompositeVert=${GEN}/composite.vert.spv" "kQDCompositeFrag=${GEN}/composite.frag.spv"
    DEPENDS "${GEN}/composite.vert.spv" "${GEN}/composite.frag.spv" scripts/spv2h.pl
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" VERBATIM)
set_source_files_properties(src/QuickDraw/QDVulkan.c PROPERTIES OBJECT_DEPENDS "${GEN}/qd_brush_spv.h")
set_source_files_properties(src/Vulkan/vk_selftest.c PROPERTIES OBJECT_DEPENDS "${GEN}/qd_brush_spv.h;${GEN}/qd_composite_spv.h")
set_source_files_properties(src/Platform/x86_64/venus.c PROPERTIES OBJECT_DEPENDS "${GEN}/qd_composite_spv.h")

# VulkanLib: the Vulkan device's entry points as a code fragment library the kernel registers (CFMLibraries.c), listed from vk_core.c.
add_custom_command(OUTPUT "${GEN}/vulkanlib_symbols.h"
    COMMAND ${PERL} scripts/mkvulkanlib.pl src/Vulkan/vk_core.c "${GEN}/vulkanlib_symbols.h"
    DEPENDS src/Vulkan/vk_core.c scripts/mkvulkanlib.pl WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" VERBATIM)
set_source_files_properties(src/CodeFragmentManager/CFMLibraries.c PROPERTIES OBJECT_DEPENDS "${GEN}/vulkanlib_symbols.h")

# ---- the Compositing Extension ('INIT', creator 'CMGR') ------------------------------------------------------------------
# A code fragment that runs in the system: its data fork is the fragment (one per CPU, fat - x86-64 only so far: QuickDraw's Vulkan
# device is the x86-64 Toolbox ROM's), its resource fork the 'cfrg' and its icon (BNDL). The kernel loads it from System Folder:Extensions.
lz_pef(CompositingExtension src/Extensions/CompositingExtension/CompositingExtension.c SYSTEM IMPORT_LIB VulkanLib
       IMPORT QDVK_GetDeviceInfo=QuickDrawVulkanLib QDVK_GetImage=QuickDrawVulkanLib QDVK_Log=QuickDrawVulkanLib
              QDVK_InstallCompositor=QuickDrawVulkanLib memcpy=InterfaceLib memset=InterfaceLib
              "Appearance_GetCompositing=AppearanceLib (ROM)")
set(CMGR_SHADER_DIR "${CMAKE_SOURCE_DIR}/src/Extensions/CompositingExtension/shaders")    # its own: the outlines' overlay shaders
foreach(stage vert frag)
    add_custom_command(OUTPUT "${GEN}/overlay.${stage}.spv"
        COMMAND ${GLSLC} -O --target-env=vulkan1.0 -I "${CMGR_SHADER_DIR}" "${CMGR_SHADER_DIR}/overlay.${stage}" -o "${GEN}/overlay.${stage}.spv"
        DEPENDS "${CMGR_SHADER_DIR}/overlay.${stage}" "${CMGR_SHADER_DIR}/overlay.glsl" VERBATIM)
endforeach()
add_custom_command(OUTPUT "${GEN}/cmgr_overlay_spv.h"
    COMMAND ${PERL} scripts/spv2h.pl "${GEN}/cmgr_overlay_spv.h" "kCMGROverlayVert=${GEN}/overlay.vert.spv" "kCMGROverlayFrag=${GEN}/overlay.frag.spv"
    DEPENDS "${GEN}/overlay.vert.spv" "${GEN}/overlay.frag.spv" scripts/spv2h.pl
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" VERBATIM)
set_source_files_properties(src/Extensions/CompositingExtension/CompositingExtension.c PROPERTIES OBJECT_DEPENDS
    "${GEN}/qd_composite_spv.h;${GEN}/cmgr_overlay_spv.h;${CMAKE_SOURCE_DIR}/include/QuickDraw/QDCompositor.h;${CMAKE_SOURCE_DIR}/include/QuickDraw/QDBrush.h;${CMAKE_SOURCE_DIR}/include/QuickDraw/QDVulkan.h")
add_custom_command(OUTPUT "${GEN}/CompositingExtension.fat.pef" "${GEN}/CompositingExtension.cfrg"
    COMMAND ${PERL} scripts/mkfatpef.pl --name CompositingExtension "${GEN}/CompositingExtension.fat.pef" "${GEN}/CompositingExtension.cfrg"
            "${CMAKE_BINARY_DIR}/lib/CompositingExtension.pef"
    DEPENDS CompositingExtension_pef "${CMAKE_BINARY_DIR}/lib/CompositingExtension.pef" scripts/mkfatpef.pl
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" VERBATIM)
add_custom_command(OUTPUT "${GEN}/CompositingExtension.rsrc"
    COMMAND ${PERL} scripts/mkbundle.pl "${GEN}/CompositingExtension_icon.rsrc" CMGR INIT resources/icons/init_compositing.svg "Compositing Extension"
    COMMAND ${PERL} scripts/mkrsrc.pl "${GEN}/CompositingExtension.rsrc" -i "${GEN}/CompositingExtension_icon.rsrc"
            -r "cfrg:0:CompositingExtension:${GEN}/CompositingExtension.cfrg"
    DEPENDS "${GEN}/CompositingExtension.cfrg" resources/icons/init_compositing.svg scripts/mkbundle.pl scripts/mkrsrc.pl
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" VERBATIM)

add_library(rom_exported OBJECT ${LZ_ROM_EXPORTED_SOURCES})
add_library(rom_rest OBJECT ${LZ_ROM_SOURCES} "${GEN}/patterns_rsrc.c" rom/unifont_blob.S rom/fonts_blob.S)
foreach(t rom_exported rom_rest)
    lz_kernel_flags(${t})
    target_compile_definitions(${t} PRIVATE TOOLBOX_ROM=1)
endforeach()
set_source_files_properties("${GEN}/patterns_rsrc.c" PROPERTIES GENERATED ON)

# Kernel services the ROM calls that are not in the host table: every symbol the ROM objects leave undefined becomes a stub
# jumping through a slot the kernel fills at boot.
set(LZ_ROM_OBJECTS $<TARGET_OBJECTS:rom_exported> $<TARGET_OBJECTS:rom_rest>)
add_custom_command(OUTPUT "${GEN}/rom_imports.S" "${GEN}/rom_imports_kernel.c"
    COMMAND ${PERL} scripts/rom_imports.pl "${NM}" "${GEN}" ${LZ_ROM_OBJECTS}
    DEPENDS rom_exported rom_rest scripts/rom_imports.pl scripts/gen_rom_imports.pl
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" VERBATIM COMMAND_EXPAND_LISTS)
add_library(rom_imports OBJECT "${GEN}/rom_imports.S")
target_include_directories(rom_imports PRIVATE ${LZ_ASM_INCLUDES})

add_custom_command(OUTPUT "${GEN}/toolbox.rom.elf"
    COMMAND "${CMAKE_C_COMPILER}" -nostdlib -static -no-pie "-Wl,-T,${CMAKE_SOURCE_DIR}/rom/linker.ld"
            -o "${GEN}/toolbox.rom.elf" ${LZ_ROM_OBJECTS} $<TARGET_OBJECTS:rom_imports>
    DEPENDS rom_exported rom_rest rom_imports ${LZ_ROM_OBJECTS} rom/linker.ld "${GEN}/rom-clean.stamp" VERBATIM COMMAND_EXPAND_LISTS)
add_custom_command(OUTPUT "${GEN}/toolbox.rom"
    COMMAND ${OBJCOPY} -O binary "${GEN}/toolbox.rom.elf" "${GEN}/toolbox.rom"
    DEPENDS "${GEN}/toolbox.rom.elf" VERBATIM)
# The symbols the kernel links against: everything global the exported part defines, plus the import table.
add_custom_command(OUTPUT "${GEN}/rom_exports.elf"
    COMMAND ${PERL} scripts/rom_exports.pl "${NM}" "${OBJCOPY}" "${GEN}/toolbox.rom.elf" "${GEN}/rom_exports.txt" "${GEN}/rom_exports.elf"
            $<TARGET_OBJECTS:rom_exported>
    DEPENDS rom_exported "${GEN}/toolbox.rom.elf" scripts/rom_exports.pl
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" VERBATIM COMMAND_EXPAND_LISTS)

# ---- the kernel ----------------------------------------------------------------------------------------------------------
set(LZ_KERNEL_ALL_SOURCES ${LZ_KERNEL_ASM_SOURCES} ${LZ_KERNEL_SOURCES}
    "${GEN}/strings_en_rsrc.c" ${LZ_STRING_SOURCES} "${GEN}/rom_imports_kernel.c" "${GEN}/patterns_rsrc.c")
list(REMOVE_DUPLICATES LZ_KERNEL_ALL_SOURCES)
if(LAZARUS_SEED_HELLO)
    list(APPEND LZ_KERNEL_ALL_SOURCES src/Platform/x86_64/hellowin_blob.S)
    set_source_files_properties(src/Platform/x86_64/hellowin_blob.S PROPERTIES OBJECT_DEPENDS "${CMAKE_BINARY_DIR}/lib/HelloWin.pef")
endif()
set_source_files_properties("${GEN}/strings_en_rsrc.c" "${GEN}/rom_imports_kernel.c" PROPERTIES GENERATED ON)
# The build's git hash, for About This Computer (a header in the build folder, rewritten only when it changes). Release builds (the release preset)
# carry none: the line is for git builds, to tell which commit one is.
option(LAZARUS_RELEASE "A release build: About This Computer shows no git build line" OFF)
add_custom_target(git_version
    COMMAND ${CMAKE_COMMAND} -DSRC=${CMAKE_SOURCE_DIR} -DOUT=${CMAKE_BINARY_DIR}/lazarus_build.h -DRELEASE=${LAZARUS_RELEASE} -P ${CMAKE_SOURCE_DIR}/cmake/GitVersion.cmake
    BYPRODUCTS "${CMAKE_BINARY_DIR}/lazarus_build.h" VERBATIM)
add_executable(kernel ${LZ_KERNEL_ALL_SOURCES})
add_dependencies(kernel git_version)
lz_kernel_flags(kernel)
set_target_properties(kernel PROPERTIES OUTPUT_NAME kernel SUFFIX .elf LINK_DEPENDS
    "${CMAKE_SOURCE_DIR}/src/Platform/x86_64/linker.ld;${GEN}/rom_exports.elf")
target_link_options(kernel PRIVATE -nostdlib -no-pie -static
    "-Wl,-T,${CMAKE_SOURCE_DIR}/src/Platform/x86_64/linker.ld" "-Wl,--just-symbols=${GEN}/rom_exports.elf")
add_custom_target(rom_exports DEPENDS "${GEN}/rom_exports.elf" "${GEN}/rom_imports.S")
add_dependencies(kernel rom_exports UserHello_pef LibTest_pef)
if(LAZARUS_SEED_HELLO)
    add_dependencies(kernel HelloWin_pef)
endif()
foreach(f "${CMAKE_BINARY_DIR}/SimpleText.rsrc" "${CMAKE_BINARY_DIR}/MacPaint.rsrc" "${CMAKE_BINARY_DIR}/ResEdit.rsrc" "${CMAKE_BINARY_DIR}/Scrapbook.rsrc"
          "${CMAKE_BINARY_DIR}/Jigsaw.rsrc" "${CMAKE_BINARY_DIR}/ScrapbookFile.rsrc" "${CMAKE_BINARY_DIR}/Login.rsrc" "${CMAKE_BINARY_DIR}/GeneralControls.rsrc" "${CMAKE_BINARY_DIR}/MousePanel.rsrc" "${CMAKE_BINARY_DIR}/KeyboardPanel.rsrc" "${CMAKE_BINARY_DIR}/DateTimePanel.rsrc" "${CMAKE_BINARY_DIR}/DiskFirstAid.rsrc" "${CMAKE_BINARY_DIR}/LabelsPanel.rsrc" "${CMAKE_BINARY_DIR}/AppleMenuOptionsPanel.rsrc")
    get_filename_component(n "${f}" NAME_WE)
    add_custom_target(${n}_rsrc DEPENDS "${f}")
    add_dependencies(kernel ${n}_rsrc)
endforeach()
add_custom_target(toolbox_rom DEPENDS "${GEN}/toolbox.rom")
# rom-clean: every build starts from a clean ROM. It removes the linked ROM and touches a stamp the ROM link depends on, so the ROM, its
# export list and the symbols the kernel links against are always made from the current objects (an exported ROM function that changed
# would otherwise leave the kernel linking against stale symbols). "cmake --build --target rom-clean" does only this.
add_custom_target(rom-clean ALL
    COMMAND ${CMAKE_COMMAND} -E remove -f "${GEN}/toolbox.rom.elf" "${GEN}/rom_exports.elf" "${GEN}/toolbox.rom"
    COMMAND ${CMAKE_COMMAND} -E touch "${GEN}/rom-clean.stamp"
    BYPRODUCTS "${GEN}/rom-clean.stamp"
    COMMENT "Removing the linked Toolbox ROM")

# ---- the UEFI loader -----------------------------------------------------------------------------------------------------
# Cross-built as a PE32+ EFI application with mingw: its native ABI is the Microsoft x64 ABI that UEFI mandates, and no gnu-efi
# install is needed. It lives on the FAT EFI System Partition and reads the kernel and the Toolbox ROM from the blessed System
# Folder of the HFS+ partition with the shared read-only HFS+ driver (src/FS/hfsplus).
add_custom_command(OUTPUT "${GEN}/startup_sun.png" "${GEN}/startup_sun.pict"
    COMMAND ${RSVG} resources/icons/menu_sun.svg -o "${GEN}/startup_sun_art.png"
    COMMAND ${MAGICK} -size 250x185 xc:white
            "(" "${GEN}/startup_sun_art.png" -background none -trim +repage -resize x172 ")"
            -gravity center -composite "${GEN}/startup_sun.png"
    COMMAND ${PERL} scripts/mkpict.pl "${GEN}/startup_sun.png" "${GEN}/startup_sun.pict" 48
    DEPENDS resources/icons/menu_sun.svg scripts/mkpict.pl
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" VERBATIM)
set(LZ_EFI_SOURCES efi/bootx86_64.c efi/pict_blob.S efi/virtio_shim.c src/Platform/x86_64/virtio_pci.c src/Platform/x86_64/virtio_snd.c src/Platform/x86_64/hda.c)
file(GLOB LZ_EFI_DEPS CONFIGURE_DEPENDS efi/*.c efi/*.h efi/*.S efi/shim/* src/FS/hfsplus/* include/FS/hfsplus.h include/BootCard.h include/PictLite.h include/jollyroger.h src/SoundManager/boot_chime_data.h)
add_custom_command(OUTPUT "${GEN}/bootx86_64.efi"
    COMMAND ${MINGW_GCC} -Wall -Wextra -Werror -O2 -ffreestanding -fno-stack-protector -fno-builtin
            -mno-red-zone -mno-sse -mno-mmx -fshort-wchar -std=gnu2x
            -Iefi/shim -Isrc/Platform/x86_64 -idirafter include -Isrc/FS/hfsplus
            "-DPICT_PATH=\"${GEN}/startup_sun.pict\""
            -nostdlib -Wl,--subsystem,10 -Wl,-e,efi_main -Wl,--image-base,0x400000
            -o "${GEN}/bootx86_64.efi" ${LZ_EFI_SOURCES}
    DEPENDS ${LZ_EFI_DEPS} "${GEN}/startup_sun.pict"
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" VERBATIM)
add_custom_target(efi_loader DEPENDS "${GEN}/bootx86_64.efi")

# ---- the disk image ------------------------------------------------------------------------------------------------------
# A small FAT EFI partition with just the loader, and the HFS+ Volume partition that holds the OS (blessed System Folder with
# the "System" file, whose data fork is the kernel, and "Toolbox ROM"). Everything else the System file carries is generated by the scripts named below.
function(lz_gen_stamp name script)
    add_custom_command(OUTPUT "${GEN}/${name}/.stamp"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${GEN}/${name}"
        COMMAND ${PERL} scripts/${script} ${ARGN} "${GEN}/${name}"
        COMMAND ${CMAKE_COMMAND} -E touch "${GEN}/${name}/.stamp"
        DEPENDS scripts/${script} scripts/mkppat.pl
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" VERBATIM)
endfunction()
lz_gen_stamp(pats gen_patterns.pl)
lz_gen_stamp(fref mkfref.pl)
lz_gen_stamp(menudef mkmenudef.pl)
lz_gen_stamp(windef mkwindef.pl)
lz_gen_stamp(cdef mkcdef.pl)
add_custom_command(OUTPUT "${GEN}/sunvars/.stamp"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${GEN}/sunvars"
    COMMAND ${PERL} scripts/mksunvars.pl "${GEN}/startup_sun.png" "${GEN}/sunvars"
    COMMAND ${CMAKE_COMMAND} -E touch "${GEN}/sunvars/.stamp"
    DEPENDS "${GEN}/startup_sun.pict" scripts/mksunvars.pl scripts/mkpict.pl
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" VERBATIM)

add_custom_command(OUTPUT "${GEN}/marble_purple.ppat"
    COMMAND ${PERL} scripts/mkppat.pl resources/patterns/marble_purple.png "${GEN}/marble_purple.ppat"
    DEPENDS resources/patterns/marble_purple.png scripts/mkppat.pl WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" VERBATIM)
foreach(pair "20242|Welcome to LazarusOS" "20241|LazarusOS is starting..." "20240|Debugger Installed" "20238|Extensions Disabled")
    string(REPLACE "|" ";" p "${pair}")
    list(GET p 0 id)
    list(GET p 1 text)
    add_custom_command(OUTPUT "${GEN}/str_${id}.bin"
        COMMAND ${PERL} scripts/mkstr.pl "${GEN}/str_${id}.bin" "${text}"
        DEPENDS scripts/mkstr.pl WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" VERBATIM)
endforeach()
add_custom_command(OUTPUT "${GEN}/about_logo.pict"
    COMMAND ${PERL} scripts/mkpict.pl resources/branding/lazarusos_logo.png "${GEN}/about_logo.pict" 128
    DEPENDS resources/branding/lazarusos_logo.png scripts/mkpict.pl WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" VERBATIM)
add_custom_command(OUTPUT "${GEN}/virtio_audio.rsrc"
    COMMAND ${PERL} scripts/mkrsrc.pl "${GEN}/virtio_audio.rsrc"
    DEPENDS scripts/mkrsrc.pl WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" VERBATIM)
# The startup screen's icons for the extensions that have one (CFM_ShowBootIcons), from their artwork.
foreach(pair "compositing|kBootIconCompositing|init_compositing.svg" "quickdraw_vulkan|kBootIconQuickDrawVulkan|init_quickdraw_vulkan.svg")
    string(REPLACE "|" ";" p "${pair}")
    list(GET p 0 stem)
    list(GET p 1 sym)
    list(GET p 2 svg)
    add_custom_command(OUTPUT "${GEN}/booticon_${stem}.h"
        COMMAND ${PERL} scripts/mkbooticon.pl resources/icons/${svg} ${sym} "${GEN}/booticon_${stem}.h"
        DEPENDS resources/icons/${svg} scripts/mkbooticon.pl WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" VERBATIM)
endforeach()
set_source_files_properties(src/CodeFragmentManager/CFMDisk.c PROPERTIES OBJECT_DEPENDS
    "${GEN}/booticon_compositing.h;${GEN}/booticon_quickdraw_vulkan.h")

# The Polaris Graphics Extension: the switch for the AMD Polaris driver (polaris.c), which runs only when this file is in Extensions.
add_custom_command(OUTPUT "${GEN}/PolarisGraphics.rsrc"
    COMMAND ${PERL} scripts/mkbundle.pl "${GEN}/PolarisGraphics.rsrc" PLRS INIT resources/icons/init_default.svg "Polaris Graphics Extension"
    DEPENDS resources/icons/init_default.svg scripts/mkbundle.pl scripts/mkrsrc.pl WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" VERBATIM)
# The QuickDraw Vulkan Extension: no code, a switch - QuickDraw draws on its Vulkan device only when this file is in Extensions.
add_custom_command(OUTPUT "${GEN}/QuickDrawVulkan.rsrc"
    COMMAND ${PERL} scripts/mkbundle.pl "${GEN}/QuickDrawVulkan.rsrc" QDVK INIT resources/icons/init_quickdraw_vulkan.svg "QuickDraw Vulkan Extension"
    DEPENDS resources/icons/init_quickdraw_vulkan.svg scripts/mkbundle.pl scripts/mkrsrc.pl WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" VERBATIM)
# Every extension of creator QEMU (the virtio ones and the Sound Blaster) carries this bundle: type INIT, the QEMU icon.
add_custom_command(OUTPUT "${GEN}/qemu_init.rsrc"
    COMMAND ${PERL} scripts/mkbundle.pl "${GEN}/qemu_init.rsrc" QEMU INIT resources/icons/init_qemu.svg "QEMU"
    DEPENDS resources/icons/init_qemu.svg scripts/mkbundle.pl scripts/mkrsrc.pl WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" VERBATIM)
add_custom_command(OUTPUT "${GEN}/LazarusOS_Zinc.rsrc"
    COMMAND ${PERL} scripts/mktheme.pl "${GEN}/LazarusOS_Zinc.rsrc" "LazarusOS Zinc"
    DEPENDS scripts/mktheme.pl scripts/mkrsrc.pl WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" VERBATIM)
add_custom_command(OUTPUT "${GEN}/Zinc_Sounds.rsrc"
    COMMAND ${PERL} scripts/mksoundset.pl "${GEN}/Zinc_Sounds.rsrc" "Zinc Sounds"
    DEPENDS scripts/mksoundset.pl scripts/mkrsrc.pl WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" VERBATIM)
file(GLOB LZ_ALERT_SOUND_FILES CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/resources/sounds/*")   # WAV / AIFF files here become alert sounds (see mksystemsnd.pl)
add_custom_command(OUTPUT "${GEN}/System_Sounds.rsrc"
    COMMAND ${PERL} scripts/mksystemsnd.pl "${GEN}/System_Sounds.rsrc"
    DEPENDS scripts/mksystemsnd.pl scripts/mkrsrc.pl ${LZ_ALERT_SOUND_FILES} WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" VERBATIM)
file(GLOB LZ_ICON_SVGS CONFIGURE_DEPENDS resources/icons/*.svg)
add_custom_command(OUTPUT "${GEN}/System_Icons.rsrc"
    COMMAND ${PERL} scripts/mkicons.pl "${GEN}/System_Icons.rsrc"
    DEPENDS scripts/mkicons.pl scripts/mkrsrc.pl ${LZ_ICON_SVGS} WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" VERBATIM)

# ---- the fat kernel and the other CPUs -----------------------------------------------------------------------------------
# The "System" file's data fork ("Lazarus Kernel") holds one kernel per CPU (scripts/mkfat.pl), and a shared library is a fat PEF64 file: one fragment per
# CPU in its data fork, a 'cfrg' member for each (scripts/mkfatpef.pl). The aarch64 and riscv64 kernels and their UEFI loaders
# are separate builds of this same source tree (src/Platform/arm64, riscv64) with their own cross toolchains, run as
# sub-builds under build/<name>; the x86_64 kernel is this build's own. Without LAZARUS_FAT the image carries x86_64 only.
set(LZ_FAT_SLICES 62=$<TARGET_FILE:kernel>)
set(LZ_FAT_LIBS AppearanceLib MemoryLib ResourceLib)                       # the shared libraries, each as one fragment per CPU
foreach(lib IN LISTS LZ_FAT_LIBS)
    set(LZ_FRAGMENTS_${lib} "${CMAKE_BINARY_DIR}/lib/${lib}.pef")             # x86_64 first
endforeach()
set(LZ_FAT_INPUTS)
set(LZ_LOADERS "BOOTX64.EFI=${GEN}/bootx86_64.efi")
if(LAZARUS_FAT)
    include(ExternalProject)
    function(lz_other_cpu name toolchain machine slice_path loader_path loader_name targets)
        set(fragment_paths)
        set(lib_targets)
        foreach(lib IN LISTS LZ_FAT_LIBS)
            list(APPEND fragment_paths "${CMAKE_BINARY_DIR}/${name}/lib/${lib}.pef")
            list(APPEND lib_targets ${lib}_pef)
        endforeach()
        ExternalProject_Add(${name}_build
            SOURCE_DIR "${CMAKE_SOURCE_DIR}" BINARY_DIR "${CMAKE_BINARY_DIR}/${name}"
            CMAKE_GENERATOR Ninja
            CMAKE_ARGS -DCMAKE_TOOLCHAIN_FILE=${CMAKE_SOURCE_DIR}/cmake/toolchains/${toolchain}.cmake -DLAZARUS_TARGET=${name}
            BUILD_COMMAND ${CMAKE_COMMAND} --build "${CMAKE_BINARY_DIR}/${name}" --target ${targets} ${lib_targets}
            INSTALL_COMMAND "" BUILD_ALWAYS ON
            BUILD_BYPRODUCTS "${CMAKE_BINARY_DIR}/${name}/${slice_path}" "${CMAKE_BINARY_DIR}/${name}/${loader_path}"
                ${fragment_paths})
        set(LZ_FAT_SLICES ${LZ_FAT_SLICES} ${machine}=${CMAKE_BINARY_DIR}/${name}/${slice_path} PARENT_SCOPE)
        set(LZ_FAT_INPUTS ${LZ_FAT_INPUTS} "${CMAKE_BINARY_DIR}/${name}/${slice_path}" PARENT_SCOPE)
        set(LZ_LOADERS ${LZ_LOADERS} "${loader_name}=${CMAKE_BINARY_DIR}/${name}/${loader_path}" PARENT_SCOPE)
        set(LZ_OTHER_CPU_TARGETS ${LZ_OTHER_CPU_TARGETS} ${name}_build PARENT_SCOPE)
        set(LZ_FAT_INPUTS ${LZ_FAT_INPUTS} "${CMAKE_BINARY_DIR}/${name}/${loader_path}" ${fragment_paths} PARENT_SCOPE)
        foreach(lib IN LISTS LZ_FAT_LIBS)
            set(LZ_FRAGMENTS_${lib} ${LZ_FRAGMENTS_${lib}} "${CMAKE_BINARY_DIR}/${name}/lib/${lib}.pef" PARENT_SCOPE)
        endforeach()
    endfunction()
    lz_other_cpu(arm64 aarch64-elf 183 src/Platform/arm64/kernel8.elf src/Platform/arm64/efi/bootaa64.efi BOOTAA64.EFI "kernel8;bootaa64")
    lz_other_cpu(riscv64 riscv64-elf 243 src/Platform/riscv64/kernel_rv64.elf src/Platform/riscv64/efi/bootrv64.efi BOOTRISCV64.EFI "kernel_rv64;bootrv64")
endif()
set(LZ_LIB_FILES)
foreach(lib IN LISTS LZ_FAT_LIBS)
    add_custom_command(OUTPUT "${GEN}/${lib}.fat.pef" "${GEN}/${lib}.cfrg"
        COMMAND ${PERL} scripts/mkfatpef.pl --name ${lib} "${GEN}/${lib}.fat.pef" "${GEN}/${lib}.cfrg" ${LZ_FRAGMENTS_${lib}}
        DEPENDS scripts/mkfatpef.pl ${lib}_pef ${LZ_FRAGMENTS_${lib}} WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" VERBATIM)
    list(APPEND LZ_LIB_FILES "${GEN}/${lib}.fat.pef" "${GEN}/${lib}.cfrg")
endforeach()
add_custom_command(OUTPUT "${GEN}/lazarus_kernel.fat"
    COMMAND ${PERL} scripts/mkfat.pl "${GEN}/lazarus_kernel.fat" ${LZ_FAT_SLICES}
    DEPENDS scripts/mkfat.pl kernel ${LZ_FAT_INPUTS} WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" VERBATIM)

set(LZ_DISK_INPUTS
    "${GEN}/bootx86_64.efi" "${GEN}/lazarus_kernel.fat" "${GEN}/toolbox.rom" "${GEN}/Patterns.rsrc" "${GEN}/Strings_en.rsrc"
    "${GEN}/pats/.stamp" "${GEN}/fref/.stamp" "${GEN}/menudef/.stamp" "${GEN}/windef/.stamp" "${GEN}/cdef/.stamp" "${GEN}/sunvars/.stamp"
    "${GEN}/str_20242.bin" "${GEN}/str_20241.bin" "${GEN}/str_20240.bin" "${GEN}/str_20238.bin" "${GEN}/about_logo.pict"
    "${GEN}/marble_purple.ppat" "${GEN}/startup_sun.pict" ${LZ_LIB_FILES} "${GEN}/POSIXLib.rsrc" "${GEN}/CarbonLib.rsrc"
    "${GEN}/LazarusOS_Zinc.rsrc" "${GEN}/Zinc_Sounds.rsrc" "${GEN}/System_Sounds.rsrc" "${GEN}/System_Icons.rsrc" "${CMAKE_SOURCE_DIR}/resources/system/KeyboardLayouts.rsrc" "${GEN}/qemu_init.rsrc" "${GEN}/virtio_audio.rsrc"
    "${GEN}/QuickDrawVulkan.rsrc"
    "${GEN}/PolarisGraphics.rsrc"
    "${GEN}/CompositingExtension.fat.pef" "${GEN}/CompositingExtension.rsrc"
    ${LZ_APP_FILES} ${LZ_FAT_INPUTS})
add_custom_command(OUTPUT "${CMAKE_BINARY_DIR}/disk.img"
    COMMAND ${CMAKE_COMMAND} -DSRC=${CMAKE_SOURCE_DIR} -DGEN=${GEN} -DBIN=${CMAKE_BINARY_DIR}
            "-DKERNEL=${GEN}/lazarus_kernel.fat" "-DLOADERS=${LZ_LOADERS}" "-DLIBS=${LZ_FAT_LIBS}" -DPERL=${PERL} -DOUT=${CMAKE_BINARY_DIR}/disk.img
            -P "${CMAKE_SOURCE_DIR}/cmake/MakeDisk.cmake"
    DEPENDS ${LZ_DISK_INPUTS} scripts/mkdisk.pl scripts/mkhfsplus.pl scripts/mkrsrc.pl
            scripts/mklabels_rsrc.pl scripts/mkdsat.pl scripts/mkfld.pl scripts/mkfmn2.pl scripts/mkfmap.pl cmake/MakeDisk.cmake
    VERBATIM)
add_custom_target(disk_image ALL DEPENDS "${CMAKE_BINARY_DIR}/disk.img")
add_dependencies(disk_image POSIXLib_pef CarbonLib_pef AppearanceLib_pef MemoryLib_pef ResourceLib_pef CompositingExtension_pef SimpleText_pef MacPaint_pef ResEdit_pef Scrapbook_pef Login_pef Jigsaw_pef GeneralControls_pef MousePanel_pef KeyboardPanel_pef DateTimePanel_pef DiskFirstAid_pef LabelsPanel_pef AppleMenuOptionsPanel_pef efi_loader toolbox_rom ${LZ_OTHER_CPU_TARGETS})

# ---- run, check ----------------------------------------------------------------------------------------------------------
add_custom_target(qemu
    COMMAND ${CMAKE_COMMAND} -DVARS=${CMAKE_BINARY_DIR}/OVMF_VARS.fd -DTEMPLATE=${LAZARUS_OVMF_VARS} -P "${CMAKE_SOURCE_DIR}/cmake/KeepFile.cmake"
    COMMAND qemu-system-x86_64 -machine q35 -m 1024 -device virtio-gpu-pci,max_outputs=1 -device virtio-tablet-pci -vga none -serial stdio -name LazarusOS
            ${LAZARUS_QEMU_FLAGS}
            -audiodev pipewire,id=spk -machine pcspk-audiodev=spk
            -device virtio-sound-pci,audiodev=spk -device sb16,audiodev=spk
            -drive if=pflash,format=raw,readonly=on,file=${LAZARUS_OVMF_CODE}
            -drive if=pflash,format=raw,file=${CMAKE_BINARY_DIR}/OVMF_VARS.fd
            -drive format=raw,file=${CMAKE_BINARY_DIR}/disk.img
    DEPENDS disk_image USES_TERMINAL VERBATIM COMMAND_EXPAND_LISTS)
if(LAZARUS_FAT)    # the same disk image under the other CPUs' firmware (edk2 on QEMU virt)
    set(LAZARUS_AA64_FIRMWARE "/usr/share/edk2/aarch64/QEMU_EFI.fd" CACHE FILEPATH "edk2 aarch64 firmware (for the qemu-arm64 target)")
    set(LAZARUS_AA64_VARS "/usr/share/edk2/aarch64/QEMU_VARS.fd" CACHE FILEPATH "edk2 aarch64 variable store template")
    set(LAZARUS_RV64_FIRMWARE "/usr/share/edk2/riscv64/RISCV_VIRT_CODE.fd" CACHE FILEPATH "edk2 riscv64 firmware (for the qemu-riscv64 target)")
    set(LAZARUS_RV64_VARS "/usr/share/edk2/riscv64/RISCV_VIRT_VARS.fd" CACHE FILEPATH "edk2 riscv64 variable store template")
    set(LAZARUS_QEMU_DISPLAY "gtk" CACHE STRING "QEMU -display backend for the qemu-arm64 target (none for a headless run)")
    add_custom_target(qemu-arm64
        COMMAND ${CMAKE_COMMAND} -DVARS=${CMAKE_BINARY_DIR}/QEMU_VARS.fd -DTEMPLATE=${LAZARUS_AA64_VARS} -P "${CMAKE_SOURCE_DIR}/cmake/KeepFile.cmake"
        COMMAND qemu-system-aarch64 -M virt -cpu cortex-a53 -m 1G -device virtio-gpu-pci -serial stdio -display ${LAZARUS_QEMU_DISPLAY}
                -name LazarusOS ${LAZARUS_QEMU_FLAGS}
                -drive if=pflash,format=raw,readonly=on,file=${LAZARUS_AA64_FIRMWARE}
                -drive if=pflash,format=raw,file=${CMAKE_BINARY_DIR}/QEMU_VARS.fd
                -drive format=raw,if=virtio,file=${CMAKE_BINARY_DIR}/disk.img
        DEPENDS disk_image USES_TERMINAL VERBATIM COMMAND_EXPAND_LISTS)
    add_custom_target(qemu-riscv64
        COMMAND ${CMAKE_COMMAND} -DVARS=${CMAKE_BINARY_DIR}/RISCV_VIRT_VARS.fd -DTEMPLATE=${LAZARUS_RV64_VARS} -P "${CMAKE_SOURCE_DIR}/cmake/KeepFile.cmake"
        COMMAND qemu-system-riscv64 -M virt -m 1G -smp 1 -nographic -serial mon:stdio -name LazarusOS ${LAZARUS_QEMU_FLAGS}
                -drive if=pflash,format=raw,unit=0,readonly=on,file=${LAZARUS_RV64_FIRMWARE}
                -drive if=pflash,format=raw,unit=1,file=${CMAKE_BINARY_DIR}/RISCV_VIRT_VARS.fd
                -drive format=raw,if=none,id=disk,file=${CMAKE_BINARY_DIR}/disk.img -device virtio-blk-pci,drive=disk
        DEPENDS disk_image USES_TERMINAL VERBATIM COMMAND_EXPAND_LISTS)
endif()
# bare-metal boot test: sudo scripts/write_usb.sh /dev/sdX   (or: cmake --build build/default --target usb_help)
add_custom_target(usb_help COMMAND ${CMAKE_COMMAND} -E echo "Write the image with: sudo scripts/write_usb.sh /dev/sdX ${CMAKE_BINARY_DIR}/disk.img" DEPENDS disk_image VERBATIM)
add_custom_target(lint COMMAND ${PERL} scripts/lint.pl WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" VERBATIM)
add_custom_target(lint-strict COMMAND ${PERL} scripts/lint.pl --strict WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" VERBATIM)
add_custom_target(check-exports COMMAND bash tools/check_exports.sh "$<TARGET_FILE:kernel>" "${CMAKE_BINARY_DIR}"
    DEPENDS kernel WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" VERBATIM)
add_custom_target(test-stdlib COMMAND ${PYTHON3} tests/stdlib/extract_and_test.py WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" VERBATIM)

# Regenerates the C icon resources from a directory of PNGs: cmake -DLAZARUS_ICON_DIR=/path/to/pngs ... --target import-icons
set(LAZARUS_ICON_DIR "" CACHE PATH "PNG directory for the import-icons target")
add_custom_target(import-icons
    COMMAND ${CMAKE_COMMAND} -DDIR=${LAZARUS_ICON_DIR} -P "${CMAKE_SOURCE_DIR}/cmake/ImportIcons.cmake"
    COMMAND ${PYTHON3} tools/gen_icons.py "${LAZARUS_ICON_DIR}" .
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" VERBATIM)

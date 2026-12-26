# Builds disk.img with scripts/mkdisk.pl. Run as: cmake -DSRC= -DGEN= -DBIN= -DKERNEL=(the fat kernel) -DLOADERS=(NAME=FILE;...) -DLIBS=(library names) -DPERL= -DOUT= -P MakeDisk.cmake
# (it is a script, not a plain command, because mkdisk takes the argument lists the generator scripts wrote to args.txt files.)
function(args_of dir outvar)
    file(READ "${GEN}/${dir}/args.txt" text)
    string(STRIP "${text}" text)
    separate_arguments(list UNIX_COMMAND "${text}")
    set(${outvar} ${list} PARENT_SCOPE)
endfunction()

function(run)
    execute_process(COMMAND ${ARGN} WORKING_DIRECTORY "${SRC}" RESULT_VARIABLE rc)
    if(NOT rc EQUAL 0)
        message(FATAL_ERROR "failed: ${ARGN}")
    endif()
endfunction()

run(${PERL} scripts/mklabels_rsrc.pl "${GEN}")
run(${PERL} scripts/mkdsat.pl "${GEN}/dsat2.bin")
run(${PERL} scripts/mkfld.pl "${GEN}")
run(${PERL} scripts/mkfmn2.pl "${GEN}")
run(${PERL} scripts/mkfmap.pl "${GEN}")

args_of(pats pats)
args_of(fref fref)
args_of(menudef menudef)
args_of(windef windef)
args_of(cdef cdef)
args_of(sunvars sunvars)

# System Folder:Preferences:System Preferences holds the desktop patterns (the 'ppat' resources; the original copy is in the resource fork of the Appearance control panel): the marble under ID 128, then the generated tiles
set(prefs_args -r "ppat:128:Marble Purple:${GEN}/marble_purple.ppat")
foreach(a IN LISTS pats)
    string(REGEX REPLACE "^r:" "" a "${a}")
    list(APPEND prefs_args -r "${a}")
endforeach()
run(${PERL} scripts/mkrsrc.pl "${GEN}/System_Preferences.rsrc" ${prefs_args})

# the files in System Folder:Templates are empty suitcases; File > New makes a copy of one
run(${PERL} scripts/mkrsrc.pl "${GEN}/Empty_Suitcase.rsrc")

# the stationery pad for a new black and white MacPaint picture: a blank document of the stationery type
run(${PERL} scripts/mkblankpaint.pl "${GEN}/MacPaint_Blank.pntg")

set(items
    "p:System Folder/Templates/MacPaint Black & White Image:sNTG/MPNT+stationery:${GEN}/MacPaint_Blank.pntg:${GEN}/Empty_Suitcase.rsrc"
    "p:System Folder/Templates/Suitcase:suit/DMOV:-:${GEN}/Empty_Suitcase.rsrc"
    "p:System Folder/Templates/Font Suitcase:FFIL/DMOV:-:${GEN}/Empty_Suitcase.rsrc"
    "p:System Folder/Templates/DA Suitcase:DFIL/DMOV:-:${GEN}/Empty_Suitcase.rsrc"
    "r:STR :-20242:Startup caption 1:${GEN}/str_20242.bin"
    "r:STR :-20241:Startup caption 2:${GEN}/str_20241.bin"
    "r:STR :-20240:Debugger Installed:${GEN}/str_20240.bin"
    "r:STR :-20238:Extensions Disabled:${GEN}/str_20238.bin"
    "r:PICT:128:LazarusOS:${GEN}/about_logo.pict"
    "r:ppat:16:Marble Purple:${GEN}/marble_purple.ppat"      # the desktop pattern: in the System file, overwritten when one is chosen
    "p:Applications/SimpleText:APPL/ttxt:-:${BIN}/SimpleText.rsrc"
    "p:Applications/MacPaint:APPL/MPNT:-:${BIN}/MacPaint.rsrc"
    "p:Applications/ResEdit:APPL/RSED:-:${BIN}/ResEdit.rsrc"
    "p:System Folder/Apple Menu Items/Scrapbook:APPL/movr:-:${BIN}/Scrapbook.rsrc"
    "p:System Folder/Apple Menu Items/Jigsaw Puzzle:APPL/jigz:-:${BIN}/Jigsaw.rsrc"
    "p:System Folder/Control Panels/General Controls:APPC/misc:-:${BIN}/GeneralControls.rsrc"
    "p:System Folder/Control Panels/Mouse:APPC/mous:-:${BIN}/MousePanel.rsrc"
    "p:System Folder/Control Panels/Keyboard:APPC/kycp:-:${BIN}/KeyboardPanel.rsrc"
    "p:System Folder/Control Panels/Date & Time:APPC/dtcp:-:${BIN}/DateTimePanel.rsrc"
    "p:Applications/Disk Tools/Disk First Aid:APPL/dfas:-:${BIN}/DiskFirstAid.rsrc"
    "p:System Folder/Control Panels/Apple Menu Options:APPC/amop:-:${BIN}/AppleMenuOptionsPanel.rsrc"
    "p:System Folder/Control Panels/Labels:APPC/labl:-:${BIN}/LabelsPanel.rsrc"
    "d:System Folder/Posix Files/usr/local/share"
    "d:System Folder/Posix Files/usr/share"
    "d:Users/root"
    "d:Users/lazarus"
    "p:System Folder/Login:LOGN/FNDR:-:${BIN}/Login.rsrc"
    "p:System Folder/Posix Files/etc/passwd:TEXT/ttxt:${SRC}/resources/posix/etc/passwd:-"
    "p:System Folder/Posix Files/etc/group:TEXT/ttxt:${SRC}/resources/posix/etc/group:-"
    "p:System Folder/Posix Files/etc/shadow:TEXT/ttxt:${SRC}/resources/posix/etc/shadow:-"
    "p:System Folder/Posix Files/etc/gshadow:TEXT/ttxt:${SRC}/resources/posix/etc/gshadow:-"
    "p:System Folder/Posix Files/etc/issue:TEXT/ttxt:${SRC}/resources/posix/etc/issue:-"
    "p:System Folder/Scrapbook File:sfil/movr:-:${BIN}/ScrapbookFile.rsrc"
    "a:Theme Files/LazarusOS Zinc:pltn/tthm:${GEN}/LazarusOS_Zinc.rsrc"
    "a:Sound Sets/Zinc Sounds:tsnd/tthm:${GEN}/Zinc_Sounds.rsrc"
    "p:System Folder/Extensions/Compositing Extension:INIT/CMGR:${GEN}/CompositingExtension.fat.pef:${GEN}/CompositingExtension.rsrc"
    "i:QuickDraw Vulkan Extension:INIT/QDVK:${GEN}/QuickDrawVulkan.rsrc"
    "i:Polaris Graphics Extension:INIT/PLRS:${GEN}/PolarisGraphics.rsrc"
    "p:System Folder/Extensions/Polaris Firmware/LICENSE.amdgpu:TEXT/ttxt:${SRC}/resources/firmware/amdgpu/LICENSE.amdgpu:-"
    "p:System Folder/Extensions/Polaris Firmware/polaris10_ce_2.bin:BINA/LZFW:${SRC}/resources/firmware/amdgpu/polaris10_ce_2.bin:-"
    "p:System Folder/Extensions/Polaris Firmware/polaris10_me_2.bin:BINA/LZFW:${SRC}/resources/firmware/amdgpu/polaris10_me_2.bin:-"
    "p:System Folder/Extensions/Polaris Firmware/polaris10_pfp_2.bin:BINA/LZFW:${SRC}/resources/firmware/amdgpu/polaris10_pfp_2.bin:-"
    "p:System Folder/Extensions/Polaris Firmware/polaris10_rlc.bin:BINA/LZFW:${SRC}/resources/firmware/amdgpu/polaris10_rlc.bin:-"
    "p:System Folder/Extensions/Polaris Firmware/polaris10_sdma1.bin:BINA/LZFW:${SRC}/resources/firmware/amdgpu/polaris10_sdma1.bin:-"
    "p:System Folder/Extensions/Polaris Firmware/polaris10_sdma.bin:BINA/LZFW:${SRC}/resources/firmware/amdgpu/polaris10_sdma.bin:-"
    "p:System Folder/Extensions/Polaris Firmware/polaris11_ce_2.bin:BINA/LZFW:${SRC}/resources/firmware/amdgpu/polaris11_ce_2.bin:-"
    "p:System Folder/Extensions/Polaris Firmware/polaris11_me_2.bin:BINA/LZFW:${SRC}/resources/firmware/amdgpu/polaris11_me_2.bin:-"
    "p:System Folder/Extensions/Polaris Firmware/polaris11_pfp_2.bin:BINA/LZFW:${SRC}/resources/firmware/amdgpu/polaris11_pfp_2.bin:-"
    "p:System Folder/Extensions/Polaris Firmware/polaris11_rlc.bin:BINA/LZFW:${SRC}/resources/firmware/amdgpu/polaris11_rlc.bin:-"
    "p:System Folder/Extensions/Polaris Firmware/polaris11_sdma1.bin:BINA/LZFW:${SRC}/resources/firmware/amdgpu/polaris11_sdma1.bin:-"
    "p:System Folder/Extensions/Polaris Firmware/polaris11_sdma.bin:BINA/LZFW:${SRC}/resources/firmware/amdgpu/polaris11_sdma.bin:-"
    "p:System Folder/Extensions/Polaris Firmware/polaris12_ce_2.bin:BINA/LZFW:${SRC}/resources/firmware/amdgpu/polaris12_ce_2.bin:-"
    "p:System Folder/Extensions/Polaris Firmware/polaris12_me_2.bin:BINA/LZFW:${SRC}/resources/firmware/amdgpu/polaris12_me_2.bin:-"
    "p:System Folder/Extensions/Polaris Firmware/polaris12_pfp_2.bin:BINA/LZFW:${SRC}/resources/firmware/amdgpu/polaris12_pfp_2.bin:-"
    "p:System Folder/Extensions/Polaris Firmware/polaris12_rlc.bin:BINA/LZFW:${SRC}/resources/firmware/amdgpu/polaris12_rlc.bin:-"
    "p:System Folder/Extensions/Polaris Firmware/polaris12_sdma1.bin:BINA/LZFW:${SRC}/resources/firmware/amdgpu/polaris12_sdma1.bin:-"
    "p:System Folder/Extensions/Polaris Firmware/polaris12_sdma.bin:BINA/LZFW:${SRC}/resources/firmware/amdgpu/polaris12_sdma.bin:-"
    "i:POSIXLib:shlb/appr:${GEN}/POSIXLib.rsrc"          # shared libraries whose code is a resource of the resource fork (the data fork is empty)
    "i:CarbonLib:shlb/appr:${GEN}/CarbonLib.rsrc"
    "i:Virtio Monitors Extension:INIT/QEMU:${GEN}/virtio_monitors.rsrc"
    "i:Virtio Audio Extension:INIT/QEMU:${GEN}/virtio_audio.rsrc"
    "i:Virtio Input Extension:INIT/QEMU:${GEN}/virtio_audio.rsrc"
    "i:HD Audio Extension:INIT/HDAU:${GEN}/virtio_audio.rsrc"
    "i:Soundblaster 16 Extension:INIT/QEMU:${GEN}/virtio_audio.rsrc"
    "p:System Folder/Preferences/System Preferences:pref/macs:-:${GEN}/System_Preferences.rsrc"
    "p:System Folder/Control Panels/Appearance:APPC/apcp:-:${GEN}/System_Preferences.rsrc"
    "r:PICT:-16506:Smiling Sun:${GEN}/startup_sun.pict"
    "r:DSAT:2:System Error:${GEN}/dsat2.bin"
    "r:STR#:-16505:Label names:${GEN}/labels_str.bin"
    "r:clut:-16505:Label colors:${GEN}/labels_clut.bin"
    "r:fld#:0:Folder descriptors:${GEN}/fld.bin"
    "r:nfd#:0:Nested folder descriptors:${GEN}/nfd.bin"
    "r:ufd#:0:User folder descriptors:${GEN}/ufd.bin"
    "r:fmap:-6046:File icons:${GEN}/fmap_icons.bin"
    "r:fmap:9710:Clipping kinds:${GEN}/fmap_kinds.bin"
    "r:STR#:9700:Clipping kind names:${GEN}/kinds_str.bin"
    "r:fmn2:129:Finder menu:${GEN}/fmn2_129.bin"
    "r:fmn2:130:Finder menu:${GEN}/fmn2_130.bin"
    "r:fmn2:131:Finder menu:${GEN}/fmn2_131.bin"
    "r:fmn2:132:Finder menu:${GEN}/fmn2_132.bin"
    "r:fmn2:133:Finder menu:${GEN}/fmn2_133.bin"
    "r:fmn2:135:Finder menu:${GEN}/fmn2_135.bin"
    "r:fmn2:136:Finder menu:${GEN}/fmn2_136.bin"
    "r:fmn2:138:Finder menu:${GEN}/fmn2_138.bin"
    "${GEN}/System_Sounds.rsrc"
    "${GEN}/System_Icons.rsrc"
    "${SRC}/resources/system/KeyboardLayouts.rsrc")

set(lib_items)
foreach(lib IN LISTS LIBS)
    list(APPEND lib_items "x:${lib}:${GEN}/${lib}.fat.pef:${GEN}/${lib}.cfrg")
endforeach()

set(loader_items)
foreach(l IN LISTS LOADERS)
    string(REPLACE "=" ":" l "${l}")
    list(APPEND loader_items "e:${l}")
endforeach()

run(${PERL} scripts/mkdisk.pl "${KERNEL}" "${GEN}/toolbox.rom" "${OUT}" ${loader_items}
    "${GEN}/Patterns.rsrc" "${GEN}/Strings_en.rsrc"
    ${fref} ${menudef} ${windef} ${cdef} ${sunvars} ${lib_items} ${items})

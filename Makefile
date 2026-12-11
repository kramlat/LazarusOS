# System 7.1 Portable Makefile
# Builds complete System 7.1 kernel (EFI-only platforms)

.DELETE_ON_ERROR:
.SUFFIXES:
.DEFAULT_GOAL := all

# Platform configuration (EFI-capable only)
# Valid: x86_64, arm64, riscv
PLATFORM ?= x86_64

# Optional: QEMU shortcut for arm64
ifeq ($(QEMU),1)
  PLATFORM = arm64
endif

# Load build configuration (default or user-specified)
CONFIG ?= default
-include config/$(CONFIG).mk

# Directories
BUILD_DIR = build
OBJ_DIR   = $(BUILD_DIR)/obj
BIN_DIR   = $(BUILD_DIR)/bin
ISO_DIR   = iso
HAL_DIR   = src/Platform/$(PLATFORM)
LINKER_SCRIPT := $(HAL_DIR)/linker.ld

# Output files
KERNEL = kernel.elf
ISO    = system71.iso

# Compiler/toolchain selection (EFI-capable platforms only)
ifeq ($(PLATFORM),x86_64)
    CC      = gcc
    AS      = as
    LD      = ld
    OBJCOPY = objcopy
    CFLAGS += -m64 -DX86_64

else ifeq ($(PLATFORM),arm64)
    CROSS_COMPILE ?= aarch64-linux-gnu-
    CC      = $(CROSS_COMPILE)gcc
    AS      = $(CROSS_COMPILE)as
    LD      = $(CROSS_COMPILE)ld
    OBJCOPY = $(CROSS_COMPILE)objcopy
    CFLAGS += -march=armv8-a -DARM64

else ifeq ($(PLATFORM),riscv)
    CROSS_COMPILE ?= riscv64-linux-gnu-
    CC      = $(CROSS_COMPILE)gcc
    AS      = $(CROSS_COMPILE)as
    LD      = $(CROSS_COMPILE)ld
    OBJCOPY = $(CROSS_COMPILE)objcopy
    CFLAGS += -march=rv64gc -mabi=lp64d -DRISCV

else
    $(error Unknown PLATFORM '$(PLATFORM)' or platform does not support EFI)
endif

# Common tools (non-platform specific)
# TODO: replace GRUB/ISO flow with EFI image builder later
GRUB = grub-mkrescue

# Flags
OPT_FLAGS = -O$(OPT_LEVEL)
ifeq ($(DEBUG_SYMBOLS),1)
  OPT_FLAGS += -g
endif

WERROR ?= -Werror
# The EFI/QEMU goals build with warnings non-fatal (current gcc rejects older code
# under -Werror). Decided at parse time so the CFLAGS stamp stays stable.
ifneq ($(filter qemu run-efi esp,$(MAKECMDGOALS)),)
  WERROR :=
endif

COMMON_CFLAGS = -DSYS71_PROVIDE_FINDER_TOOLBOX=1 \
         -ffreestanding -fno-builtin -fno-stack-protector -nostdlib \
         -fno-pic -fno-pie \
         -Wall -Wextra -Wformat=2 -Wmissing-prototypes -Wmissing-declarations -Wshadow -Wcast-qual \
         -Wpointer-arith -Wstrict-prototypes -Wno-unused-parameter \
         -Wundef -Wvla -Wcast-align -Wlogical-op -Wduplicated-cond -Wduplicated-branches \
         -Wnull-dereference -Wjump-misses-init -Warray-bounds=2 -Wshift-overflow=2 \
         $(OPT_FLAGS) -fno-inline -fno-optimize-sibling-calls -I./include -I./src -std=c2x \
         -Wuninitialized -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0 \
         -Wno-multichar -Wno-pointer-sign -Wno-sign-compare \
         $(WERROR) \
         -fno-common -fno-delete-null-pointer-checks \
         -MMD -MP

# Platform-specific compiler flags (EFI-capable platforms only)
ifeq ($(PLATFORM),x86_64)
    # x86_64, UEFI, long mode
    CFLAGS  = $(COMMON_CFLAGS) -m64 -mcmodel=kernel -mno-red-zone -DX86_64   # interrupts run on the kernel stack: no red zone
    ASFLAGS =
    LDFLAGS = -nostdlib -no-pie
    ifeq ($(strip $(GESTALT_MACHINE_TYPE)),)
      GESTALT_MACHINE_TYPE := x86_64_efi
    endif

else ifeq ($(PLATFORM),arm64)
    # ARM 64-bit (AArch64), UEFI-capable (QEMU virt or real hardware)
    AARCH64_PREFIX := $(shell command -v aarch64-elf-gcc >/dev/null 2>&1 && echo aarch64-elf || echo aarch64-linux-gnu)
    CC      = $(AARCH64_PREFIX)-gcc
    AS      = $(AARCH64_PREFIX)-as
    LD      = $(AARCH64_PREFIX)-ld
    AR      = $(AARCH64_PREFIX)-ar
    CFLAGS  = $(COMMON_CFLAGS) -march=armv8-a -ffreestanding -DARM64
    ASFLAGS = -march=armv8-a
    LDFLAGS = -nostdlib -no-pie -Wl,--allow-multiple-definition -Wl,-z,execstack
    LINKER_SCRIPT := $(HAL_DIR)/link_qemu.ld
    ifeq ($(strip $(GESTALT_MACHINE_TYPE)),)
      GESTALT_MACHINE_TYPE := arm64_efi
    endif

else ifeq ($(PLATFORM),riscv)
    # RISC-V 64-bit, EFI-like boot via EDK2/Limine
    CFLAGS  = $(COMMON_CFLAGS) -march=rv64gc -mabi=lp64d -DRISCV
    ASFLAGS =
    LDFLAGS = -nostdlib -no-pie
    ifeq ($(strip $(GESTALT_MACHINE_TYPE)),)
      GESTALT_MACHINE_TYPE := riscv64_efi
    endif

else
    $(error Unknown PLATFORM '$(PLATFORM)' or platform does not support EFI)
endif

CFLAGS += -DDEFAULT_GESTALT_MACHINE_TYPE=$(GESTALT_MACHINE_TYPE)
CFLAGS += -DEXPANDMEM_FULL_IMPL=1

BEZEL_STYLE ?= auto
ifeq ($(strip $(BEZEL_STYLE)),rounded)
  CFLAGS += -DDEFAULT_BEZEL_STYLE=1
else ifeq ($(strip $(BEZEL_STYLE)),flat)
  CFLAGS += -DDEFAULT_BEZEL_STYLE=2
else
  CFLAGS += -DDEFAULT_BEZEL_STYLE=0
endif

# Add feature flags based on configuration
ifeq ($(ENABLE_RESOURCES),1)
  CFLAGS += -DENABLE_RESOURCES=1
endif
ifeq ($(ENABLE_FILEMGR_EXTRA),1)
  CFLAGS += -DENABLE_FILEMGR_EXTRA=1
endif
ifeq ($(ENABLE_PROCESS_COOP),1)
  CFLAGS += -DENABLE_PROCESS_COOP=1
endif
ifeq ($(MODERN_INPUT_ONLY),1)
  CFLAGS += -DMODERN_INPUT_ONLY=1
endif

# Resource files
RSRC_JSON = patterns.json
RSRC_BIN  = Patterns.rsrc
PATTERN_RESOURCE ?= resources/patterns_authentic_color.json

# 68K Interpreter for ARM Raspberry Pi Support
# The 68K interpreter is platform-independent and included unconditionally in all builds.
# It enables System 7.1 classic Mac applications to run on both x86 and ARM (Raspberry Pi 3/4/5).
# The interpreter uses explicit big-endian byte ordering for cross-platform compatibility.

C_SOURCES_CORE = \
    src/main.c \
    src/CodeFragmentManager/CFM.c \
    src/CodeFragmentManager/CFMLibraries.c \
    src/CodeFragmentManager/CFMDisk.c \
    src/boot.c \
    src/SystemInit.c \
    src/ExpandMem.c

C_SOURCES_SYS71 = \
    src/System71StdLib.c \
    src/System/SystemTheme.c \
    src/ToolboxCompat.c \
    src/Toolbox/IconUtilities.c

C_SOURCES_FINDER = \
    src/Finder/finder_main.c \
    src/Finder/desktop_manager.c \
    src/Finder/folder_window.c \
    src/Finder/finder_alias.c \
    src/Finder/alias_manager.c \
    src/Finder/trash_folder.c \
    src/Finder/font_suitcase.c \
    src/Finder/finder_labels.c \
    src/Finder/finder_confirm.c \
    src/Finder/finder_menus.c \
    src/Finder/force_quit.c \
    src/Finder/wallpaper_menu.c \
    src/Finder/folder_icon_file.c \
    src/Finder/app_list.c \
    src/Finder/app_palette.c \
    src/Finder/launch_anim.c \
    src/Finder/AboutThisMac.c \
    src/Finder/GetInfo.c \
    src/Finder/Find.c

C_SOURCES_QUICKDRAW = \
    src/Appearance/Appearance.c \
    src/QuickDraw/QuickDrawCore.c \
    src/QuickDraw/Bitmaps.c \
    src/QuickDraw/QuickDrawPlatform.c \
    src/QuickDraw/quickdraw_pictures.c \
    src/QuickDraw/CursorManager.c \
    src/QuickDraw/Coordinates.c \
    src/QuickDraw/Regions.c \
    src/QuickDraw/Pictures.c \
    src/QuickDraw/ColorQuickDraw.c \
    src/QuickDraw/GWorld.c \
    src/QuickDraw/Patterns.c \
    src/QuickDraw/display_bezel.c

C_SOURCES_OSUTILS = \
    src/OSUtils/OSUtilsTraps.c \
    src/OSUtils/Munger.c \
    src/OSUtils/DateTime.c \
    src/OSUtils/QueueUtilities.c \
    src/OSUtils/BitManipulation.c \
    src/OSUtils/BitwiseOperations.c \
    src/OSUtils/FixedPointMath.c \
    src/OSUtils/MemoryUtilities.c \
    src/OSUtils/DebugUtils.c

C_SOURCES_PLATFORM = \
    src/Platform/WindowPlatform.c

C_SOURCES_STUBS = \
    src/sys71_stubs.c \
    src/runtime_stubs.c

C_SOURCES_PLATFORM_x86_64 = \
    src/Platform/x86_64/io.c \
    src/Platform/x86_64/ata.c \
    src/Platform/x86_64/ps2.c \
    src/Platform/x86_64/pci.c \
    src/Platform/x86_64/pci_irq.c \
    src/Platform/x86_64/xhci.c \
    src/Platform/x86_64/ehci.c \
    src/Platform/x86_64/uhci.c \
    src/Platform/x86_64/usb_core.c \
    src/Platform/x86_64/e1000.c \
    src/Platform/x86_64/mmio.c \
    src/Platform/x86_64/pram.c \
    src/Display/DisplayManager.c \
    src/Platform/x86_64/virtio_pci.c \
    src/Platform/x86_64/virtio_gpu.c \
    src/Platform/x86_64/virtio_snd.c \
    src/Platform/x86_64/network.c \
    src/Platform/x86_64/gdt.c \
    src/MemoryMgr/PhysicalPages.c \
    src/Platform/x86_64/usermode.c \
    src/Platform/x86_64/toolbox_bridge.c \
    src/Platform/x86_64/idt.c \
    src/Platform/x86_64/crash.c \
    src/Platform/x86_64/pic.c \
    src/Platform/x86_64/pit.c \
    src/Platform/x86_64/rtc.c \
    src/Platform/x86_64/platform_info.c \
    src/Platform/x86_64/hal_boot.c \
    src/Platform/x86_64/hal_input.c

C_SOURCES_PLATFORM_arm64 = \
    src/Platform/arm64/uart_qemu.c \
    src/Platform/arm64/hal_boot.c \
    src/Platform/arm64/serial.c \
    src/Platform/arm64/timer.c \
    src/Platform/arm64/dtb.c \
    src/Platform/arm64/virtio_gpu.c \
    src/Platform/arm64/virtio_pci.c \
    src/Platform/arm64/virtio_input.c \
    src/Platform/arm64/virtio_blk.c \
    src/Platform/arm64/mmu.c \
    src/Platform/arm64/cache.c \
    src/Platform/arm64/exception_handlers.c \
    src/Platform/arm64/string.c \
    src/Platform/arm64/printf.c \
    src/Platform/arm64/io.c \
    src/Platform/arm64/hal_input.c \
    src/Platform/arm64/platform_info.c \
    src/Platform/arm64/storage.c \
    src/Platform/arm64/dwc2.c \
    src/Platform/arm64/usb_core.c \
    src/Platform/arm64/usb_hid.c \
    src/Platform/arm64/sdhci.c \
    src/Platform/arm64/display.c

C_SOURCES_PLATFORM_riscv = \
    src/Platform/riscv/hal_boot.c \
    src/Platform/riscv/mmu.c \
    src/Platform/riscv/clint.c \
    src/Platform/riscv/plic.c \
    src/Platform/riscv/platform_info.c \
    src/Platform/riscv/io.c \
    src/Platform/riscv/virtio_blk.c \
    src/Platform/riscv/virtio_gpu.c \
    src/Platform/riscv/virtio_input.c

C_SOURCES_COLORMANAGER = \
    src/ColorManager/ColorManager.c \

C_SOURCES_SOUND = \
    src/SoundManager/SoundManagerBareMetal.c \
    src/SoundManager/SoundHardwarePC.c \
    src/SoundManager/SoundBackend.c \
    src/SoundManager/SoundBackend_HDA.c \
    src/SoundManager/SoundBackend_SB16.c \
    src/SoundManager/SoundBackend_Virtio.c \
    src/SoundManager/SoundEffects.c \
    src/SoundManager/SoundBlaster16.c \
    src/SoundManager/DMA_Controller.c

C_SOURCES_MENU = \
    src/MenuManager/AppleMenuItems.c \
    src/MenuManager/MenuManagerCore.c \
    src/MenuManager/MenuBarServer.c \
    src/MenuManager/MenuSelection.c \
    src/MenuManager/MenuDisplay.c \
    src/MenuManager/menu_savebits.c \
    src/MenuManager/MenuBitsPool.c \
    src/MenuManager/MenuTitleTracking.c \
    src/MenuManager/MenuTrack.c \
    src/MenuManager/PopUpList.c \
    src/MenuManager/ContextualMenu.c \
    src/DragManager/DragManager.c \
    src/Image/ImageMem.c \
    src/Image/ImageDecode.c \
    src/Image/Inflate.c \
    src/Image/PngDecode.c \
    src/Image/BmpDecode.c \
    src/Image/GifDecode.c \
    src/Image/JpegDecode.c \
    src/Image/Wallpaper.c \
    src/Image/WallpaperState.c \
    src/MenuManager/MenuAppleIcon.c \
    src/MenuManager/MenuBarSkin.c \
    src/MenuManager/MenuDefProcs.c \
    src/MenuManager/MenuAppIcon.c \
    src/MenuManager/MenuItems.c \
    src/MenuManager/MenuResources.c \
    src/MenuManager/platform_stubs.c \
    src/MenuManager/menu_stubs.c \
    src/MenuCommands.c

C_SOURCES_ICONS = \
    src/Finder/Icon/icon_system.c \
    src/Finder/Icon/icon_resources.c \
    src/Finder/Icon/icon_resolver.c \
    src/Finder/desktop_db.c \
    src/FolderManager/FolderManager.c \
    src/Finder/Icon/icon_draw.c \
    src/Finder/Icon/icon_label.c \
    src/trash_icons.c \
    src/color_icons.c \
    src/Resources/Icons/hd_icon.c

C_SOURCES_FONT = \
    src/FontManager/FontManagerCore.c \
    src/FontManager/FontResourceLoader.c \
    src/FontManager/FontStyleSynthesis.c \
    src/FontManager/FontScaling.c \
    src/test_fontmgr.c \
    src/FontManager/UnicodeFont.c \
    src/FontManager/OutlineFont.c

C_SOURCES_PATTERN = \
    src/PatternMgr/pattern_manager.c \
    src/PatternMgr/pattern_resources.c \
    src/PatternMgr/pram_prefs.c \
    src/Resources/pattern_data.c

C_SOURCES_RESOURCES = \
    src/Resources/happy_mac_icon.c \
    src/Resources/generated/icons_generated.c \
    src/Resources/generated/icon_standins.c \
    src/Resources/ResourceData.c \
    src/patterns_rsrc.c \
    src/strings_en_rsrc.c \
    src/simple_resource_manager.c

C_SOURCES_CONTROL_PANELS = \
    src/ControlPanels/cdev_desktop.c

C_SOURCES_CONTROL_PANELS = \
    src/ControlPanels/cdev_desktop.c \
    src/ControlPanels/cdev_monsound.c \
    src/ControlPanels/cdev_registry.c \
    src/ControlPanels/labels_cdev.c \
    src/ColorPicker/GetColor.c \
    src/ControlPanels/sound_cdev.c \
    src/ControlPanels/mouse_cdev.c \
    src/ControlPanels/keyboard_cdev.c \
    src/ControlPanels/control_strip.c \
    src/Datetime/datetime_cdev.c

C_SOURCES_CONTROL_MANAGER = \
    src/ControlManager/ControlManagerCore.c \
    src/ControlManager/ControlTracking.c \
    src/ControlManager/ScrollbarControls.c \
    src/ControlManager/AppearanceControls.c \
    src/ControlManager/StandardControls.c \
    src/ControlManager/ControlDefProcs.c \
    src/ControlManager/ControlResources.c \
    src/ControlManager/ControlSmoke.c \
    src/control_stubs.c

C_SOURCES_LOCALE = \
    src/LocaleManager/LocaleManager.c

C_SOURCES_FS = \
    src/FS/hfs_diskio.c \
    src/FS/hfs_volume.c \
    src/FS/hfs_btree.c \
    src/FS/hfs_catalog.c \
    src/FS/hfs_file.c \
    src/FS/vfs.c \
    src/FS/trash.c \
    src/FS/vfs_ops.c

C_SOURCES_MEMORY = \
    src/MemoryMgr/MemoryManager.c \
    src/MemoryMgr/memory_manager_core.c \
    src/MemoryMgr/heap_compaction.c \
    src/MemoryMgr/blockmove_optimization.c \
    src/MemoryMgr/HandleUtilities.c \
    src/MemoryMgr/MemoryInitialization.c

C_SOURCES_DESK_MANAGER = \
    src/DeskManager/DeskManagerCore.c \
    src/DeskManager/DeskManagerStubs.c \
    src/DeskManager/BuiltinDAs.c \
    src/DeskManager/DALoader.c \
    src/DeskManager/SystemMenu.c \
    src/DeskManager/DAPreferences.c \
    src/DeskManager/KeyCaps.c \
    src/DeskManager/Notepad.c \
    src/DeskManager/Calculator.c \
    src/DeskManager/AlarmClock.c \
    src/DeskManager/Chooser.c

C_SOURCES_DIALOG_MANAGER = \
    src/DialogManager/DialogManagerCore.c \
    src/DialogManager/DialogManagerStubs.c \
    src/DialogManager/ModalDialogs.c \
    src/DialogManager/AlertDialogs.c \
    src/DialogManager/AlertSmoke.c \
    src/DialogManager/DialogEvents.c \
    src/DialogManager/DialogItems.c \
    src/DialogManager/DialogResourceParser.c \
    src/DialogManager/DialogDrawing.c \
    src/DialogManager/DialogEditText.c \
    src/DialogManager/dialog_manager_private.c \
    src/DialogManager/DialogHelpers.c \
    src/DialogManager/DITLBuilder.c \
    src/DialogManager/DialogKeyboard.c

C_SOURCES_STANDARD_FILE = \
    src/StandardFile/StandardFile.c \
    src/StandardFile/StandardFileHAL_Shims.c \
    src/StandardFile/Pack3_StandardFile.c

C_SOURCES_PACKAGE_MANAGER = \
    src/PackageManager/StringConversion.c \
    src/PackageManager/DateTimeFormatting.c \
    src/PackageManager/StringUtilities.c \
    src/PackageManager/StringManipulation.c \
    src/PackageManager/StringComparison.c \
    src/PackageManager/CharacterClassification.c \
    src/PackageManager/InternationalUtilities.c \
    src/PackageManager/PackageManagerCore.c \
    src/PackageManager/TextEncodingUtils.c \
    src/PackageManager/InternationalOrdering.c \
    src/PackageManager/Pack4_SANE.c \
    src/PackageManager/Pack6_InternationalUtils.c \
    src/PackageManager/Pack7_BinaryDecimal.c \
    src/PackageManager/Pack_Stubs.c

C_SOURCES_FILE_MANAGER = \
    src/FileManager.c \
    src/FileManagerStubs.c

C_SOURCES_EVENT_MANAGER = \
    src/EventManager/event_manager.c \
    src/EventManager/EventGlobals.c \
    src/EventManager/ModernInput.c \
    src/EventManager/EventDispatcher.c \
    src/EventManager/MouseEvents.c \
    src/EventManager/KeyboardEvents.c \
    src/EventManager/AppSwitcher.c \
    src/EventManager/SystemEvents.c

C_SOURCES_PROCESS_MANAGER = \
    src/ProcessMgr/ProcessManager.c \
    src/ProcessMgr/AppFileManager.c \
    src/ProcessMgr/ProcessAPI.c \
    src/ProcessMgr/ApplicationMenu.c \
    src/ProcessMgr/AppLauncher.c

C_SOURCES_CPU = \
    src/CPU/CPUBackend.c \
    src/CPU/m68k_interp/M68KBackend.c \
    src/CPU/m68k_interp/M68KDecode.c \
    src/CPU/m68k_interp/M68KOpcodes.c \
    src/CPU/m68k_interp/LowMemGlobals.c \
    src/CPU/ppc_interp/PPCBackend.c \
    src/CPU/ppc_interp/PPCOpcodes.c

C_SOURCES_SEGMENT_LOADER = \
    src/SegmentLoader/SegmentLoader.c \
    src/SegmentLoader/CodeParser.c \
    src/SegmentLoader/A5World.c \
    src/SegmentLoader/SegmentLoaderTest.c

C_SOURCES_TEXTEDIT = \
    src/TextEdit/TextEdit.c \
    src/TextEdit/TextEditDraw.c \
    src/TextEdit/TextEditInput.c \
    src/TextEdit/TextEditScroll.c \
    src/TextEdit/TextEditClipboard.c \
    src/TextEdit/TextBreak.c \
    src/TextEdit/TextEditTest.c

C_SOURCES_WINDOW_MANAGER = \
    src/WindowManager/WindowDisplay.c \
    src/WindowManager/WindowDefProcs.c \
    src/WindowManager/AppearanceRefresh.c \
    src/WindowManager/WindowEvents.c \
    src/WindowManager/WindowManagerCore.c \
    src/WindowManager/WindowManagerHelpers.c \
    src/WindowManager/WindowDragging.c \
    src/WindowManager/LiveDrag.c \
    src/WindowManager/WindowResizing.c \
    src/WindowManager/WindowLayering.c \
    src/WindowManager/WindowParts.c \
    src/WindowManager/WindowGeometry.c \
    src/WindowManager/WindowRegions.c

C_SOURCES_TIME_MANAGER = \
    src/TimeManager/PlatformTime.c \
    src/TimeManager/TimeBase.c \
    src/TimeManager/MicrosecondTimer.c \
    src/TimeManager/TimeManager.c \
    src/TimeManager/TimeManagerCore.c \
    src/TimeManager/TimerInterrupts.c \
    src/TimeManager/TimerTasks.c

C_SOURCES_APPS = \
    src/Apps/SimpleText/SimpleText.c \
    src/Apps/SimpleText/STDocument.c \
    src/Apps/SimpleText/STView.c \
    src/Apps/SimpleText/STMenus.c \
    src/Apps/SimpleText/STFileIO.c \
    src/Apps/SimpleText/STClipboard.c \
    src/Apps/MacPaint/MacPaint_Core.c \
    src/Apps/MacPaint/MacPaint_Tools.c \
    src/Apps/MacPaint/MacPaint_FileIO.c \
    src/Apps/MacPaint/MacPaint_Menus.c \
    src/Apps/MacPaint/MacPaint_Advanced.c \
    src/Apps/MacPaint/MacPaint_Integration.c \
    src/Apps/MacPaint/MacPaint_EventLoop.c \
    src/Apps/MacPaint/MacPaint_Rendering.c \
    src/Apps/MacPaint/MacPaint_Main.c

C_SOURCES_STARTUP = \
    src/StartupScreen/StartupScreen.c \
    src/StartupScreen/BootScreen.c \
    src/StartupScreen/BootKeys.c

# Source files
C_SOURCES = \
    $(C_SOURCES_CORE) \
    $(C_SOURCES_SYS71) \
    $(C_SOURCES_FINDER) \
    $(C_SOURCES_OSUTILS) \
    $(C_SOURCES_MENU) \
    $(C_SOURCES_ICONS) \
    $(C_SOURCES_RESOURCES) \
    $(C_SOURCES_CONTROL_PANELS) \
    $(C_SOURCES_CONTROL_MANAGER) \
    $(C_SOURCES_LOCALE) \
    $(C_SOURCES_FS) \
    $(C_SOURCES_DESK_MANAGER) \
    $(C_SOURCES_DIALOG_MANAGER) \
    $(C_SOURCES_STANDARD_FILE) \
    $(C_SOURCES_PACKAGE_MANAGER) \
    $(C_SOURCES_FILE_MANAGER) \
    $(C_SOURCES_EVENT_MANAGER) \
    $(C_SOURCES_PROCESS_MANAGER) \
    $(C_SOURCES_CPU) \
    $(C_SOURCES_SEGMENT_LOADER) \
    $(C_SOURCES_TEXTEDIT) \
    $(C_SOURCES_APPS) \
    $(C_SOURCES_STARTUP) \
    $(C_SOURCES_PLATFORM)
# The stubs fill Toolbox entry points that have no implementation yet; the kernel
# does not link without them (the committed Makefile always built them in).
C_SOURCES += $(C_SOURCES_STUBS)
ifeq ($(PLATFORM),x86_64)
    C_SOURCES += $(C_SOURCES_PLATFORM_x86_64)
    # The Memory Manager lives in the Toolbox ROM on this platform; the kernel
    # reaches it through the thunks in rom_client.c.
    C_SOURCES += src/Toolbox/rom_client.c
else ifeq ($(PLATFORM),arm64)
    C_SOURCES += $(C_SOURCES_PLATFORM_arm64)
else ifeq ($(PLATFORM),riscv)
    C_SOURCES += $(C_SOURCES_PLATFORM_riscv)
else
    $(error PLATFORM '$(PLATFORM)' does not support EFI)
endif
ifneq ($(PLATFORM),x86_64)
    C_SOURCES += $(C_SOURCES_MEMORY)
    C_SOURCES += $(C_SOURCES_TIME_MANAGER)   # on x86_64 the Time Manager is in the ROM
endif
# On x86_64 the Color Manager and Sound Manager are in the Toolbox ROM.
ifneq ($(PLATFORM),x86_64)
    C_SOURCES += $(C_SOURCES_COLORMANAGER) $(C_SOURCES_SOUND) $(C_SOURCES_PATTERN) $(C_SOURCES_QUICKDRAW) $(C_SOURCES_FONT) $(C_SOURCES_WINDOW_MANAGER)
endif

C_SOURCES_INTEGRATION = \
    src/Integration/IntegrationTests.c

C_SOURCES_PHASE2 = \
    src/Integration/Phase2_EventDispatch.c \
    src/Integration/Phase2_FileIO.c \
    src/Integration/Phase2_DialogManager.c \
    src/Integration/Phase2_TextEdit.c \
    src/Integration/Phase2_QuickDraw.c \
    src/Integration/Phase2_WindowManager.c \
    src/Integration/Phase2_AppStartup.c \
    src/Integration/Phase2_SoundManager.c \
    src/Integration/Phase2_Rendering.c

C_SOURCES_RESOURCE_MGR = \
    src/ResourceMgr/ResourceMgr.c \
    src/ResourceMgr/StringResources.c

C_SOURCES_FILEMGR_EXTRA = \
    src/FileMgr/btree_services.c \
    src/FileMgr/extent_manager.c \
    src/FileMgr/tfs_dispatch.c \
    src/FileMgr/volume_manager.c

C_SOURCES_GESTALT = \
    src/Gestalt/Gestalt.c \
    src/Gestalt/GestaltBuiltins.c

C_SOURCES_PROCESS_COOP = \
    src/ProcessMgr/CooperativeScheduler.c \
    src/ProcessMgr/EventIntegration.c

C_SOURCES_SCRAP = \
    src/ScrapManager/ScrapManager.c

C_SOURCES_LIST = \
    src/ListManager/ListManager.c \
    src/ListManager/list_manager.c \
    src/ListManager/ListSmoke.c \
    src/ListManager/Pack0_ListManager.c

C_SOURCES_EXTENSIONS = \
    src/ExtensionManager/ExtensionManagerCore.c \
    src/ExtensionManager/CDEFLoader.c \
    src/ExtensionManager/ControlPanelManager.c \
    src/ExtensionManager/DRVRLoader.c \
    src/ExtensionManager/FKEYLoader.c \
    src/ExtensionManager/DefLoader.c

C_SOURCES_SPEECH = \
    src/SpeechManager/SpeechManagerCore.c \
    src/SpeechManager/SpeechOutput_Stub.c \
    src/SpeechManager/SpeechSmoke.c

C_SOURCES_NOTIFICATION = \
    src/NotificationManager/NotificationManagerCore.c

ifeq ($(INTEGRATION_TESTS),1)
    C_SOURCES += $(C_SOURCES_INTEGRATION)
    CFLAGS += -DINTEGRATION_TESTS=1
endif

ifeq ($(PHASE2_TESTS),1)
    C_SOURCES += $(C_SOURCES_PHASE2)
    CFLAGS += -DPHASE2_TESTS=1
endif

# On x86_64 the Resource Manager is in the Toolbox ROM, not the kernel.
ifeq ($(ENABLE_RESOURCES),1)
  ifneq ($(PLATFORM),x86_64)
    C_SOURCES += $(C_SOURCES_RESOURCE_MGR)
  endif
endif

ifeq ($(ENABLE_FILEMGR_EXTRA),1)
    C_SOURCES += $(C_SOURCES_FILEMGR_EXTRA)
endif

# On x86_64 the Gestalt Manager is in the Toolbox ROM, not the kernel.
ifeq ($(ENABLE_GESTALT),1)
  ifneq ($(PLATFORM),x86_64)
    C_SOURCES += $(C_SOURCES_GESTALT)
  endif
    CFLAGS += -DENABLE_GESTALT=1
endif

ifeq ($(ENABLE_PROCESS_COOP),1)
    C_SOURCES += $(C_SOURCES_PROCESS_COOP)
endif

ifeq ($(ENABLE_SCRAP),1)
    C_SOURCES += $(C_SOURCES_SCRAP)
    CFLAGS += -DENABLE_SCRAP=1 -DSCRAP_SELFTEST=1 -DDEBUG_DOUBLECLICK=1
endif

ifeq ($(ENABLE_LIST),1)
    C_SOURCES += $(C_SOURCES_LIST)
    CFLAGS += -DENABLE_LIST=1
    ifeq ($(LIST_SMOKE_TEST),1)
        CFLAGS += -DLIST_SMOKE_TEST=1
    endif
endif

# On x86_64 the Extension Manager is in the Toolbox ROM, not the kernel.
ifneq ($(PLATFORM),x86_64)
    C_SOURCES += $(C_SOURCES_EXTENSIONS)
endif
CFLAGS += -DENABLE_EXTENSIONS=1

C_SOURCES += $(C_SOURCES_SPEECH)
CFLAGS += -DENABLE_SPEECH=1

ifeq ($(SPEECH_SMOKE_TEST),1)
    CFLAGS += -DSPEECH_SMOKE_TEST=1
endif

C_SOURCES += $(C_SOURCES_NOTIFICATION)
CFLAGS += -DENABLE_NOTIFICATION=1

ifeq ($(CTRL_SMOKE_TEST),1)
    CFLAGS += -DCTRL_SMOKE_TEST=1
endif

ifeq ($(ALERT_SMOKE_TEST),1)
    CFLAGS += -DALERT_SMOKE_TEST=1
endif

ASM_SOURCES = $(HAL_DIR)/platform_boot.S
ifeq ($(PLATFORM),x86)
ASM_SOURCES += $(HAL_DIR)/idt.S
endif
ifeq ($(PLATFORM),arm64)
ASM_SOURCES += $(HAL_DIR)/exceptions.S
endif

ASM_SOURCES = $(HAL_DIR)/platform_boot.S

ifeq ($(PLATFORM),x86_64)
    ASM_SOURCES += $(HAL_DIR)/idt.S $(HAL_DIR)/usermode.S $(HAL_DIR)/userhello_blob.S $(HAL_DIR)/simpletext_blob.S
    ifdef SEED_HELLO
        ASM_SOURCES += $(HAL_DIR)/hellowin_blob.S
        CFLAGS += -DSEED_HELLO=1
    endif
endif

ifeq ($(PLATFORM),arm64)
    ASM_SOURCES += $(HAL_DIR)/exceptions.S
endif

ifeq ($(PLATFORM),riscv)
    ASM_SOURCES += $(HAL_DIR)/trap_entry.S
endif

C_OBJECTS   = $(patsubst src/%.c,$(OBJ_DIR)/%.o,$(C_SOURCES))
ASM_OBJECTS = $(patsubst %.S,$(OBJ_DIR)/%.o,$(notdir $(ASM_SOURCES)))
OBJECTS     = $(ASM_OBJECTS) $(C_OBJECTS)

DEPS = $(C_OBJECTS:.o=.d)
-include $(DEPS)

BUILD_DIRS = $(BUILD_DIR) $(OBJ_DIR) $(BIN_DIR) $(ISO_DIR)

$(BUILD_DIRS):
	@mkdir -p $@

GCC_MIN_VERSION = 7.0
PYTHON_MIN_VERSION = 3.6

.PHONY: check-tools
check-tools:
	@PLATFORM=$(PLATFORM) scripts/check_tool_versions.sh $(GCC_MIN_VERSION) $(PYTHON_MIN_VERSION)

all: check-tools $(RSRC_BIN) $(KERNEL)

$(RSRC_BIN): $(RSRC_JSON) $(PATTERN_RESOURCE) gen_rsrc.py | $(BUILD_DIR)
	@echo "GEN $(RSRC_BIN)"
	@python3 gen_rsrc.py $(RSRC_JSON) $(PATTERN_RESOURCE) $(RSRC_BIN)
	@test -f $(RSRC_BIN) || { echo "ERROR: $(RSRC_BIN) not created"; exit 1; }
	@echo "✓ Resource file generated successfully"


src/patterns_rsrc.c: $(RSRC_BIN)
	@echo "XXDC $<"
	@echo '/* Auto-generated from Patterns.rsrc */' > $@
	@echo 'const unsigned char patterns_rsrc_data[] = {' >> $@
	@xxd -i < $< >> $@
	@echo '};' >> $@
	@echo 'const unsigned int patterns_rsrc_size = sizeof(patterns_rsrc_data);' >> $@

$(BUILD_DIR)/Strings_en.rsrc: resources/strings/en.json gen_rsrc.py | $(BUILD_DIR)
	@echo "GEN Strings_en.rsrc"
	@python3 gen_rsrc.py resources/strings/en.json $@

src/strings_en_rsrc.c: $(BUILD_DIR)/Strings_en.rsrc
	@echo "XXDC Strings_en.rsrc"
	@echo '/* Auto-generated from Strings_en.rsrc */' > $@
	@echo 'const unsigned char strings_en_rsrc_data[] = {' >> $@
	@xxd -i < $< >> $@
	@echo '};' >> $@
	@echo 'const unsigned int strings_en_rsrc_size = sizeof(strings_en_rsrc_data);' >> $@

LOCALES := en fr de es ja zh ko ru uk pl cs sq bg hr da nl et fi el hu is it lv lt mk me no pt ro sk sl sv tr hi tw ar bn ur

$(BUILD_DIR)/Strings_%.rsrc: resources/strings/%.json gen_rsrc.py | $(BUILD_DIR)
	@echo "GEN Strings_$*.rsrc"
	@python3 gen_rsrc.py resources/strings/$*.json $@

src/strings_%_rsrc.c: $(BUILD_DIR)/Strings_%.rsrc
	@echo "XXDC Strings_$*.rsrc"
	@echo '/* Auto-generated from Strings_$*.rsrc */' > $@
	@echo 'const unsigned char strings_$*_rsrc_data[] = {' >> $@
	@xxd -i < $< >> $@
	@echo '};' >> $@
	@echo 'const unsigned int strings_$*_rsrc_size = sizeof(strings_$*_rsrc_data);' >> $@

# Optional locale resources (add LOCALE_xx=1 to enable)
$(foreach L,$(LOCALES), \
  $(if $(filter 1,$(LOCALE_$(L))), \
    $(eval CFLAGS += -DLOCALE_$(L)=1) \
    $(eval C_SOURCES += src/strings_$(L)_rsrc.c) \
  ) \
)

CFLAGS_STAMP := $(BUILD_DIR)/.cflags
$(shell mkdir -p $(BUILD_DIR); \
        printf '%s' '$(CFLAGS)' | cmp -s - $(CFLAGS_STAMP) 2>/dev/null || \
        printf '%s' '$(CFLAGS)' > $(CFLAGS_STAMP))

$(KERNEL): $(OBJECTS) $(LINKER_SCRIPT) $(if $(filter x86_64,$(PLATFORM)),build/rom_exports.elf build/rom_imports_kernel.o) | $(BUILD_DIR)
	@echo "LD $(KERNEL)"

ifeq ($(PLATFORM),x86_64)
	$(CC) $(LDFLAGS) -Wl,-T,$(LINKER_SCRIPT) -Wl,--just-symbols=build/rom_exports.elf -nostdlib -static -o $(KERNEL) $(OBJECTS) $(ROM_IMPORTS_OBJ)
endif

ifeq ($(PLATFORM),arm64)
	$(CC) $(LDFLAGS) -Wl,-T,$(LINKER_SCRIPT) -nostdlib -static -o $(KERNEL) $(OBJECTS)
endif

ifeq ($(PLATFORM),riscv)
	$(CC) $(LDFLAGS) -Wl,-T,$(LINKER_SCRIPT) -nostdlib -static -o $(KERNEL) $(OBJECTS)
endif

	@test -f $(KERNEL) || { echo "ERROR: Kernel not created"; exit 1; }
	@echo "✓ Kernel linked successfully ($(shell stat -c%s $(KERNEL) 2>/dev/null || stat -f%z $(KERNEL) 2>/dev/null) bytes)"

# Define source directories for vpath search
vpath %.c src:src/System:src/QuickDraw:src/WindowManager:src/MenuManager:src/ControlManager \
          src/EventManager:src/DialogManager:src/StandardFile:src/TextEdit:src/ListManager \
          src/ScrapManager:src/ProcessMgr:src/TimeManager:src/SoundManager:src/FontManager \
          src/Gestalt:src/MemoryMgr:src/ResourceMgr:src/FileMgr:src/FS:src/Finder \
          src/Finder/Icon:src/DeskManager:src/ControlPanels:src/PatternMgr:src/Resources \
          src/Resources/Icons:src/Apps/SimpleText:src/Apps/MacPaint:src/Platform:src/Platform/x86_64:src/Platform/arm:src/Platform/arm64:src/Platform/ppc:src/PrintManager \
          src/HelpManager:src/ComponentManager:src/EditionManager:src/NotificationManager \
          src/PackageManager:src/NetworkExtension:src/ColorManager:src/CommunicationToolbox \
          src/GestaltManager:src/SpeechManager:src/BootLoader \
          src/SegmentLoader:src/CPU:src/CPU/m68k_interp:src/DeviceManager:src/Keyboard \
          src/Datetime:src/Calculator:src/Chooser:src/StartupScreen:src/OSUtils \
          src/LocaleManager:src/TextEncoding
vpath %.S $(HAL_DIR)

# Compile assembly files
$(OBJ_DIR)/%.o: %.S | $(OBJ_DIR)
	@mkdir -p $(dir $@)
	@echo "AS $<"
ifeq ($(PLATFORM),arm64)
	@$(CC) -E -DQEMU_BUILD $< | $(AS) -march=armv8-a - -o $@
else
	@$(AS) $(ASFLAGS) $< -o $@
endif

# Compile C files (single rule for all directories via vpath)
$(OBJ_DIR)/%.o: %.c $(CFLAGS_STAMP) | $(OBJ_DIR)
	@mkdir -p $(dir $@)
	@echo "CC $<"
	@$(CC) $(CFLAGS) -c $< -o $@

# Special targets for stubs
build/obj/universal_stubs.o: src/universal_stubs.c
	@echo "CC src/universal_stubs.c"
	@$(CC) $(CFLAGS) -c src/universal_stubs.c -o build/obj/universal_stubs.o

build/obj/ultimate_stubs.o: src/ultimate_stubs.c
	@echo "CC src/ultimate_stubs.c"
	@$(CC) $(CFLAGS) -c src/ultimate_stubs.c -o build/obj/ultimate_stubs.o

# Platform-specific build targets
ifeq ($(PLATFORM),arm)
# ARM targets - create raw SD image
sd: $(KERNEL)
	@echo "Creating raw SD image for Raspberry Pi..."
	@dd if=/dev/zero of=system71.img bs=512 count=20480
	@dd if=$(KERNEL) of=system71.img bs=512 seek=2048 conv=notrunc
	@echo "✓ SD image created: system71.img"

iso: sd
	@echo "Note: Use 'make sd' to create bootable SD card image"

run: $(KERNEL)
	@echo "Running ARM kernel in QEMU..."
	qemu-system-arm -M raspi3 -kernel $(KERNEL) -m 512 -serial stdio -nographic

debug: $(KERNEL)
	qemu-system-arm -M raspi3 -kernel $(KERNEL) -m 512 -serial stdio -nographic -s -S
else ifeq ($(PLATFORM),ppc)
# PowerPC targets

# Bootloader target
BOOTLOADER_SRC = src/Platform/ppc/boot.fs
BOOTLOADER = $(BUILD_DIR)/boot.fs

$(BOOTLOADER): $(BOOTLOADER_SRC) | $(BUILD_DIR)
	@cp $(BOOTLOADER_SRC) $(BOOTLOADER)
	@echo "✓ Bootloader copied to $(BOOTLOADER)"

run: $(KERNEL) $(BOOTLOADER)
	@echo "Running PowerPC kernel in QEMU (mac99 machine)..."
	@echo "Kernel will be preloaded at 0x01000000"
	@echo "OpenBIOS will automatically detect and boot it"
	@echo "Serial output will appear below:"
	@echo "---"
	@echo ""
	@echo "Note: If boot hangs after 'Booting...', the kernel is loaded."
	@echo "This is the documented OpenBIOS -kernel bug workaround."
	@echo ""
	qemu-system-ppc -M mac99 -m 512 -serial stdio -monitor none -nographic \
		-device loader,file=$(KERNEL),addr=0x01000000,cpu-num=0

debug: $(KERNEL)
	@echo "Running PowerPC kernel in QEMU debug mode..."
	@echo "NOTE: OpenBIOS kernel boot may hang. This is a firmware bug."
	qemu-system-ppc -M mac99 -kernel $(KERNEL) -m 512 -serial stdio -nographic -s -S

test-qemu: $(KERNEL)
	@echo "Testing QEMU PPC boot (verbose output)..."
	@echo "  Machine: mac99 (Open Firmware compatible)"
	@echo "  Kernel: $(KERNEL)"
	@echo "  Memory: 512 MB"
	@echo ""
	@echo "To debug with GDB:"
	@echo "  make PLATFORM=ppc debug"
	@echo "  (in another terminal) powerpc-linux-gnu-gdb $(KERNEL)"
	@echo "  (gdb) target remote :1234"
	@echo "  (gdb) continue"
	@echo ""
	qemu-system-ppc -M mac99 -kernel $(KERNEL) -m 512 -serial stdio -nographic -trace 'enable=*' -d int 2>&1 | head -200

# Build OF Forth bootloader (no compilation needed, just copy)
bootloader: $(BOOTLOADER)
	@echo "Bootloader target completed"

# PowerPC kernel binary (raw format for direct execution)
KERNEL_BIN = kernel.bin

$(KERNEL_BIN): $(KERNEL)
	@echo "Converting ELF kernel to raw binary..."
	@$(OBJCOPY) -O binary $(KERNEL) $(KERNEL_BIN)
	@echo "✓ Binary kernel: $(KERNEL_BIN)"

# PowerPC disk image creation (no partition table, just FAT32)
# Uses mtools to avoid requiring root or mount privileges
PPC_DISK_IMAGE = ppc_system71.img

$(PPC_DISK_IMAGE): $(KERNEL) $(KERNEL_BIN)
	@echo "Creating PowerPC disk image (FAT32, 32 MB)..."
	@echo "  Image: $(PPC_DISK_IMAGE)"
	@echo "  Contents: kernel.elf and kernel.bin"
	@echo ""
	@# Create 32 MB FAT32 disk image using dd
	@dd if=/dev/zero of=$(PPC_DISK_IMAGE) bs=1M count=32 2>/dev/null
	@# Format as FAT32 with mtools-compatible label
	@mkfs.fat -F 32 -n "System71" $(PPC_DISK_IMAGE) 2>/dev/null
	@# Copy both ELF and binary kernel to disk
	@mcopy -i $(PPC_DISK_IMAGE) $(KERNEL) ::kernel.elf
	@mcopy -i $(PPC_DISK_IMAGE) $(KERNEL_BIN) ::kernel.bin
	@# Verify contents
	@echo "Disk contents:"
	@mdir -i $(PPC_DISK_IMAGE) -a ::
	@echo ""
	@echo "✓ Disk image created: $(PPC_DISK_IMAGE)"
	@echo ""
	@echo "Boot methods:"
	@echo "  make PLATFORM=ppc disk-run     (ELF boot attempt)"
	@echo "  make PLATFORM=ppc boot-bin     (raw binary boot)"

# Build bootable ISO/disk for PPC
iso: $(PPC_DISK_IMAGE)
	@echo "PPC disk image ready at $(PPC_DISK_IMAGE)"

# Boot from disk image with ELF
disk-run: $(PPC_DISK_IMAGE)
	@echo "Booting from disk image (ELF)..."
	@echo "Using OF 'boot' command for client interface setup"
	@echo ""
	@echo "At OpenBIOS prompt (0 >), use:"
	@echo "  boot hd:,\\kernel.elf"
	@echo ""
	qemu-system-ppc -M mac99 -m 512 -serial stdio -monitor none -nographic \
		-drive file=$(PPC_DISK_IMAGE),format=raw,if=ide

# Boot from disk image with raw binary
boot-bin: $(PPC_DISK_IMAGE)
	@echo "Booting from disk image (raw binary)..."
	@echo "Using Forth loader to load kernel.bin directly"
	@echo ""
	@echo "At OpenBIOS prompt (0 >), you can also manually:"
	@echo "  1000000 to load-base"
	@echo "  \" hd:,\\kernel.bin\" load"
	@echo "  1000000 execute"
	@echo ""
	qemu-system-ppc -M mac99 -m 512 -serial stdio -monitor none -nographic \
		-drive file=$(PPC_DISK_IMAGE),format=raw,if=ide
else
# x86 targets - create ISO image
iso: $(ISO)

$(ISO): $(KERNEL) grub.cfg | $(ISO_DIR)/boot/grub
	@echo "Creating bootable ISO..."
	@cp $(KERNEL) $(ISO_DIR)/boot/
	@cp grub.cfg $(ISO_DIR)/boot/grub/grub.cfg
	@# No -d flag: pinning to i386-pc built a BIOS-only ISO with no EFI boot
	@# image, so it simply would not start on any UEFI-only machine (most
	@# ThinkPads and Macs made after ~2015, where CSM is disabled or absent).
	@# Letting grub-mkrescue auto-detect emits every installed platform, giving
	@# a hybrid ISO that boots via both BIOS and UEFI.
	@$(GRUB) -o $(ISO) $(ISO_DIR)
	@# grub-mkrescue does not fail when the EFI modules or mtools are missing -
	@# it just drops the UEFI boot image and exits 0. The result still boots in
	@# QEMU and on older PCs, so the regression is invisible until someone tries
	@# a UEFI-only machine. Assert both entries are actually present.
	@$(MAKE) --no-print-directory verify-iso

# Verify the ISO carries boot images for both firmware types.
.PHONY: verify-iso
verify-iso:
	@if ! command -v xorriso >/dev/null 2>&1; then \
		echo "⚠ xorriso not found - skipping ISO boot-catalog verification"; \
		exit 0; \
	fi; \
	catalog=$$(xorriso -indev $(ISO) -report_el_torito plain 2>/dev/null); \
	if ! echo "$$catalog" | grep -q 'boot img.*BIOS'; then \
		echo "✗ ISO has no BIOS boot image - it will not boot legacy/CSM machines"; \
		exit 1; \
	fi; \
	if ! echo "$$catalog" | grep -q 'boot img.*UEFI'; then \
		echo "✗ ISO has no UEFI boot image - it will NOT boot modern machines."; \
		echo "  Install the missing pieces and rebuild:"; \
		echo "    sudo apt-get install grub-efi-amd64-bin mtools"; \
		exit 1; \
	fi; \
	echo "✓ ISO is hybrid: bootable via both BIOS and UEFI"

# Run with QEMU (PC speaker with PulseAudio backend)
# VGA: std (standard VGA, no corruption during boot)
# Resolution: Detected automatically from GRUB/multiboot framebuffer
run: $(ISO)
	qemu-system-i386 -cdrom $(ISO) -drive file=test_disk.img,format=raw,if=ide -m 1024 -vga std -serial file:/tmp/serial.log \
		-audiodev pa,id=snd0,server=/run/user/$(shell id -u)/pulse/native -machine pcspk-audiodev=snd0 -device sb16,audiodev=snd0

# Run with QEMU + xHCI + USB HID (mouse/keyboard) for USB input testing
run-usb: $(ISO)
	qemu-system-i386 -cdrom $(ISO) -drive file=test_disk.img,format=raw,if=ide -m 1024 -vga std -serial file:/tmp/serial.log \
		-device qemu-xhci,id=xhci -device usb-kbd,bus=xhci.0 -device usb-tablet,bus=xhci.0 \
		-audiodev pa,id=snd0,server=/run/user/$(shell id -u)/pulse/native -machine pcspk-audiodev=snd0 -device sb16,audiodev=snd0

# Debug with QEMU
debug: $(ISO)
	qemu-system-i386 -cdrom $(ISO) -drive file=test_disk.img,format=raw,if=ide -m 1024 -vga std -s -S

sd:
	@echo "Note: Use 'make iso' to create bootable ISO image"
endif

# Clean
clean:
	rm -rf $(BUILD_DIR) obj isodir iso system71.iso kernel.elf src/patterns_rsrc.c src/strings_*_rsrc.c

# Show compilation info
info:
	@echo "════════════════════════════════════════════════════════════════"
	@echo "  Build Information"
	@echo "════════════════════════════════════════════════════════════════"
	@echo "Platform: $(PLATFORM)"
	@if [ "$(PLATFORM)" = "arm" ]; then \
		echo "Pi Model: $(if $(PI_MODEL),$(PI_MODEL),runtime-detected)"; \
		echo "ARM Architecture: $(ARM_ARCH)"; \
		echo "CPU: $(PI_CPU_NAME) @ $(PI_CPU_FREQ) MHz"; \
	fi
	@echo "C Sources: $(words $(C_SOURCES)) files"
	@echo "ASM Sources: $(words $(ASM_SOURCES)) files"
	@echo "Total Objects: $(words $(OBJECTS)) files"
	@echo ""
	@echo "Usage Examples:"
	@echo "  make import-icons ICON_DIR=/path/to/pngs"
	@echo "  make PLATFORM=arm PI_MODEL=pi4 clean all"
	@echo "════════════════════════════════════════════════════════════════"

# Check exported symbols against allowlist
check-exports: kernel.elf
	@bash tools/check_exports.sh

# Differential test of the in-tree C string/memory routines against the host
# libc, with guard bytes around every destination buffer. Needs no kernel
# build - it extracts the pure routines from src/System71StdLib.c and compiles
# them natively. Catches the class of bug where strncpy wrote one byte past
# its destination for every caller in the tree.
.PHONY: test-stdlib
test-stdlib:
	@python3 tests/stdlib/extract_and_test.py

# Help target - show available commands
.PHONY: help
help: ## Show this help message
	@echo "════════════════════════════════════════════════════════════════"
	@echo "  System 7.1 Portable Build System"
	@echo "════════════════════════════════════════════════════════════════"
	@echo ""
	@echo "USAGE:"
	@echo "  make [target] [PLATFORM=...] [PI_MODEL=...] [CONFIG=...] [options]"
	@echo ""
	@echo "MAIN TARGETS:"
	@echo "  all              Build kernel (default target)"
	@echo "  iso              Create bootable ISO image (x86) or SD image (ARM)"
	@echo "  sd               Create raw SD card image (ARM only)"
	@echo "  run              Run kernel in QEMU with serial logging"
	@echo "  debug            Launch QEMU in debug mode (waits for GDB)"
	@echo "  clean            Remove all build artifacts"
	@echo "  check-tools      Verify build tool versions"
	@echo "  check-exports    Validate exported symbol surface"
	@echo "  info             Show build statistics"
	@echo "  help             Show this help message"
	@echo "  import-icons ICON_DIR=...   Generate C icon resources from PNGs"
	@echo ""
	@echo "PLATFORM OPTIONS:"
	@echo "  PLATFORM=x86     Build for x86 (default)"
	@echo "  PLATFORM=arm     Build for ARM (Raspberry Pi)"
	@echo "  PLATFORM=ppc     Build for PowerPC (experimental)"
	@echo ""
	@echo "RASPBERRY PI MODEL OPTIONS (ARM only):"
	@echo "  PI_MODEL=pi3     Build for Raspberry Pi 3 (ARMv6z, Cortex-A53)"
	@echo "  PI_MODEL=pi4     Build for Raspberry Pi 4 (ARMv7-A, Cortex-A72)"
	@echo "  PI_MODEL=pi5     Build for Raspberry Pi 5 (ARMv7-A, Cortex-A76)"
	@echo "  PI_MODEL=        Runtime detection (default)"

.PHONY: import-icons
import-icons:
	@if [ -z "$(ICON_DIR)" ]; then echo "ERROR: ICON_DIR not set"; exit 1; fi
	@echo "Generating icons from $(ICON_DIR) ..."
	@python3 tools/gen_icons.py "$(ICON_DIR)" .
	@echo "✓ Generated icons: include/Resources/icons_generated.h, src/Resources/generated/icons_generated.c"

.PHONY: build-configurations

build-configurations:
	@echo "════════════════════════════════════════════════════════════════"
	@echo "BUILD CONFIGURATIONS:"
	@echo "════════════════════════════════════════════════════════════════"
	@echo ""
	@echo "CONFIG OPTIONS (stored in config/*.mk):"
	@echo "  CONFIG=default   Standard development build (default)"
	@echo "  CONFIG=debug     Debug build with smoke tests enabled"
	@echo "  CONFIG=release   Optimized release build"
	@echo ""
	@echo "PLATFORM AND MODEL OPTIONS:"
	@echo "  PLATFORM=x86             Build for x86 PC (default)"
	@echo "  PLATFORM=arm             Build for ARM (Raspberry Pi)"
	@echo "  PLATFORM=ppc             Build for PowerPC (experimental)"
	@echo "  PI_MODEL=pi3             Raspberry Pi 3 (ARMv6z, 1.2 GHz Cortex-A53)"
	@echo "  PI_MODEL=pi4             Raspberry Pi 4 (ARMv7-A, 1.5 GHz Cortex-A72)"
	@echo "  PI_MODEL=pi5             Raspberry Pi 5 (ARMv7-A, 2.4 GHz Cortex-A76)"
	@echo "  PI_MODEL=                Runtime detection (default)"
	@echo ""
	@echo "FEATURE FLAGS (override in config/*.mk or command line):"
	@echo "  ENABLE_RESOURCES=1       Enable Resource Manager"
	@echo "  ENABLE_FILEMGR_EXTRA=1   Enable File Manager extras"
	@echo "  ENABLE_PROCESS_COOP=1    Enable cooperative scheduling"
	@echo "  ENABLE_GESTALT=1         Enable Gestalt Manager"
	@echo "  ENABLE_SCRAP=1           Enable Scrap Manager"
	@echo "  ENABLE_LIST=1            Enable List Manager"
	@echo "  CTRL_SMOKE_TEST=1        Enable Control Manager tests"
	@echo "  LIST_SMOKE_TEST=1        Enable List Manager tests"
	@echo "  ALERT_SMOKE_TEST=1       Enable Alert Dialog tests"
	@echo "  OPT_LEVEL=0-3            Optimization level (0=none, 1=default, 2-3=release)"
	@echo "  DEBUG_SYMBOLS=0/1        Include debug symbols"
	@echo ""
	@echo "EXAMPLES:"
	@echo "  make                           Build x86 with defaults"
	@echo "  make -j8                       Parallel build with 8 jobs"
	@echo "  make CONFIG=debug              Build with debug configuration"
	@echo "  make CONFIG=release iso        Build optimized ISO"
	@echo "  make PLATFORM=arm PI_MODEL=pi4 Build for Raspberry Pi 4 explicitly"
	@echo "  make PLATFORM=arm PI_MODEL=pi3 Build for Raspberry Pi 3"
	@echo "  make PLATFORM=arm PI_MODEL=pi5 Build for Raspberry Pi 5"
	@echo "  make PLATFORM=arm              Build with runtime Pi detection"
	@echo "  make PLATFORM=ppc             Build experimental PowerPC image"
	@echo "  make clean all                 Clean rebuild"
	@echo "  make CTRL_SMOKE_TEST=1         Build with control tests"
	@echo ""
	@echo "BUILD INFORMATION:"
	@echo "  Run 'make info' to see current build configuration details"
	@echo ""
	@echo "PARALLEL BUILDS:"
	@echo "  Use 'make -j<N>' for parallel compilation (recommended)"
	@echo "  Example: make -j\$$(nproc)      Use all CPU cores"
	@echo ""
	@echo "CROSS-COMPILATION:"
	@echo "  ARM builds require arm-linux-gnueabihf cross-compiler"
	@echo "  Install with: sudo apt-get install gcc-arm-linux-gnueabihf"
	@echo "  PowerPC builds use powerpc-linux-gnu toolchains (override CROSS_COMPILE as needed)"
	@echo ""
	@echo "For more information, see docs/BUILD_SYSTEM_IMPROVEMENTS.md"
	@echo "════════════════════════════════════════════════════════════════"

# Include dependency files (auto-generated by -MMD -MP)
-include $(DEPS)

# ---- Toolbox ROM (x86_64): managers built as a flat image embedded in the EFI loader ----
# patterns_rsrc.c is the shipped pattern resources: resource data belongs in the ROM.
# (The kernel keeps its own copy for simple_resource_manager.c.)
ROM_SOURCES = $(C_SOURCES_WINDOW_MANAGER) $(C_SOURCES_MEMORY) $(C_SOURCES_RESOURCE_MGR) $(C_SOURCES_GESTALT) \
              $(C_SOURCES_TIME_MANAGER) $(C_SOURCES_EXTENSIONS) \
              $(C_SOURCES_COLORMANAGER) $(C_SOURCES_SOUND) $(C_SOURCES_PATTERN) \
              $(C_SOURCES_QUICKDRAW) $(C_SOURCES_FONT) \
              src/patterns_rsrc.c rom/rom_main.c rom/rom_libc.c
ROM_OBJECTS = $(patsubst %.c,build/rom/%.o,$(ROM_SOURCES)) build/rom/rom/unifont_blob.o build/rom/rom/fonts_blob.o
ROM_BIN     = build/toolbox.rom
ROM_IMPORTS_OBJ = build/rom_imports_kernel.o

$(ROM_IMPORTS_OBJ): build/rom_imports_kernel.c
	@$(CC) $(CFLAGS) -c $< -o $@

build/unifont.bin: resources/fonts/unifont-18.0.02-bmp.hex scripts/gen_unifont.pl
	@mkdir -p build
	@perl scripts/gen_unifont.pl $< $@

build/rom/rom/fonts_blob.o: rom/fonts_blob.S $(wildcard resources/fonts/ttf/*.ttf)
	@mkdir -p $(dir $@)
	@echo "ROM AS $<"
	@$(CC) -c $< -o $@

build/rom/rom/unifont_blob.o: rom/unifont_blob.S build/unifont.bin
	@mkdir -p $(dir $@)
	@echo "ROM AS $<"
	@$(CC) -c $< -o $@

build/rom/%.o: %.c $(CFLAGS_STAMP)
	@mkdir -p $(dir $@)
	@echo "ROM CC $<"
	@$(CC) $(CFLAGS) -DTOOLBOX_ROM=1 -c $< -o $@

# Kernel services the ROM calls that are not in the host table: every symbol the ROM
# objects leave undefined becomes a stub jumping through a slot the kernel fills at boot.
build/rom_imports.txt: $(ROM_OBJECTS)
	@nm -g --defined-only $(ROM_OBJECTS) | awk 'NF==3 {print $$3}' | sort -u > build/rom_defined.tmp
	@nm -u $(ROM_OBJECTS) | awk 'NF==2 {print $$2}' | sort -u | comm -23 - build/rom_defined.tmp | grep -v "^__rom_" > $@
	@rm -f build/rom_defined.tmp

build/rom_imports.S build/rom_imports_kernel.c: build/rom_imports.txt scripts/gen_rom_imports.pl
	@perl scripts/gen_rom_imports.pl build/rom_imports.txt build/rom_imports.S build/rom_imports_kernel.c

build/rom_imports.o: build/rom_imports.S
	@$(CC) -c $< -o $@

build/toolbox.rom.elf: $(ROM_OBJECTS) build/rom_imports.o rom/linker.ld
	@echo "ROM LD $@"
	@$(CC) -nostdlib -static -no-pie -Wl,-T,rom/linker.ld -o $@ $(ROM_OBJECTS) build/rom_imports.o

# QuickDraw is large and shares data with the kernel, so it is not called through the
# function table: the kernel links against the ROM's own symbols (the ROM sits at a
# fixed address, as a classic ROM did). QuickDraw's, the Font Manager's and `qd` are exported.
ROM_QD_OBJECTS = $(patsubst %.c,build/rom/%.o,$(C_SOURCES_QUICKDRAW) $(C_SOURCES_FONT) $(C_SOURCES_WINDOW_MANAGER))

build/rom_exports.txt: $(ROM_QD_OBJECTS) build/rom/rom/rom_main.o
	@nm -g --defined-only $(ROM_QD_OBJECTS) | awk 'NF==3 && $$2 ~ /[TDBRVWC]/ {print $$3}' > $@
	@echo qd >> $@
	@echo rom_import_slots >> $@
	@echo rom_import_count >> $@
	@sort -u -o $@ $@

build/rom_exports.elf: build/toolbox.rom.elf build/rom_exports.txt
	@objcopy --keep-global-symbols=build/rom_exports.txt $< $@

$(ROM_BIN): build/toolbox.rom.elf
	@objcopy -O binary $< $@
	@echo "✓ Toolbox ROM: $$(stat -c%s $@) bytes"

-include $(ROM_OBJECTS:.o=.d)

# ---- EFI boot (x86_64): loader + kernel on a FAT ESP directory, no GRUB ----
ESP_DIR = build/esp
OVMF_CODE ?= /usr/share/edk2/x64/OVMF_CODE.4m.fd
OVMF_VARS ?= /usr/share/edk2/x64/OVMF_VARS.4m.fd

.PHONY: efi esp run-efi qemu
# PICT -16506: the smiling sun the startup card shows - embedded in the loader (stage 1) and handed to
# the kernel (stage 2), and kept in the System file's resource fork too.
$(BUILD_DIR)/startup_sun.pict: resources/icons/menu_sun.png scripts/mkpict.pl
	@mkdir -p $(BUILD_DIR)
	@magick -size 250x185 xc:white \( resources/icons/menu_sun.png -background none -trim +repage -resize x172 \) -gravity center -composite $(BUILD_DIR)/startup_sun.png
	@perl scripts/mkpict.pl $(BUILD_DIR)/startup_sun.png $@ 48

efi: $(BUILD_DIR)/startup_sun.pict
	@$(MAKE) --no-print-directory -C efi

# The disk image: a small FAT EFI partition with just the loader, and the HFS+ Volume partition
# that holds the OS (blessed System Folder with "Lazarus Kernel" and "Toolbox ROM").
DISK_IMG = build/disk.img
$(BUILD_DIR)/marble_purple.ppat: resources/patterns/marble_purple.png scripts/mkppat.pl
	@mkdir -p $(BUILD_DIR)
	@perl scripts/mkppat.pl $< $@

# the Desktop Patterns control panel's extra colour tiles (ppat 129 up), drawn by scripts/gen_patterns.pl
$(BUILD_DIR)/pats/.stamp: scripts/gen_patterns.pl scripts/mkppat.pl
	@mkdir -p $(BUILD_DIR)/pats
	@perl scripts/gen_patterns.pl $(BUILD_DIR)/pats
	@touch $@

# the System file's FREF resources (file types of BNDL 0, signature MACS), see scripts/mkfref.pl
$(BUILD_DIR)/fref/.stamp: scripts/mkfref.pl
	@mkdir -p $(BUILD_DIR)/fref
	@perl scripts/mkfref.pl $(BUILD_DIR)/fref
	@touch $@

# the System file's own menu definitions (MBDF 0, MDEF 0), see scripts/mkmenudef.pl
$(BUILD_DIR)/menudef/.stamp: scripts/mkmenudef.pl
	@mkdir -p $(BUILD_DIR)/menudef
	@perl scripts/mkmenudef.pl $(BUILD_DIR)/menudef
	@touch $@

# the System file's own window definitions (WDEF 0, WDEF 1), see scripts/mkwindef.pl
$(BUILD_DIR)/windef/.stamp: scripts/mkwindef.pl
	@mkdir -p $(BUILD_DIR)/windef
	@perl scripts/mkwindef.pl $(BUILD_DIR)/windef
	@touch $@

# the System file's own control definitions (CDEF 0, 1, 8), see scripts/mkcdef.pl
$(BUILD_DIR)/cdef/.stamp: scripts/mkcdef.pl
	@mkdir -p $(BUILD_DIR)/cdef
	@perl scripts/mkcdef.pl $(BUILD_DIR)/cdef
	@touch $@

# the startup card at the other depths and sizes (PICT -16505..-16501), see scripts/mksunvars.pl
$(BUILD_DIR)/sunvars/.stamp: $(BUILD_DIR)/startup_sun.pict scripts/mksunvars.pl scripts/mkpict.pl
	@mkdir -p $(BUILD_DIR)/sunvars
	@perl scripts/mksunvars.pl $(BUILD_DIR)/startup_sun.png $(BUILD_DIR)/sunvars
	@touch $@

# the two startup-card captions as System file strings (the real System shows them as PICT -20242 / -20241)
$(BUILD_DIR)/str_20242.bin: scripts/mkstr.pl
	@mkdir -p $(BUILD_DIR)
	@perl scripts/mkstr.pl $@ "Welcome to LazarusOS"
$(BUILD_DIR)/str_20241.bin: scripts/mkstr.pl
	@mkdir -p $(BUILD_DIR)
	@perl scripts/mkstr.pl $@ "LazarusOS is starting..."
$(BUILD_DIR)/str_20240.bin: scripts/mkstr.pl
	@mkdir -p $(BUILD_DIR)
	@perl scripts/mkstr.pl $@ "Debugger Installed"
$(BUILD_DIR)/str_20238.bin: scripts/mkstr.pl
	@mkdir -p $(BUILD_DIR)
	@perl scripts/mkstr.pl $@ "Extensions Disabled"

# AppearanceLib: the Appearance Manager as a shared library file (System Folder:Extensions), an LO64 PEF made by
# scripts/elf2pef.pl from the same source the ROM builds. The object is position independent and its calls into the
# toolkit (QuickDraw, the VFS, a few libc functions) are imports from InterfaceLib. Stopgap until the system builds its own.
LIB_CFLAGS = $(filter-out -fno-pic -fno-pie -MMD -MP -mcmodel=kernel,$(CFLAGS)) -fPIC -fno-plt -DTOOLBOX_ROM=1
$(BUILD_DIR)/lib/AppearanceLib.o: src/Appearance/Appearance.c include/Appearance/Appearance.h $(CFLAGS_STAMP)
	@mkdir -p $(BUILD_DIR)/lib
	@$(CC) $(LIB_CFLAGS) -c $< -o $@
$(BUILD_DIR)/lib/AppearanceLib.so: $(BUILD_DIR)/lib/AppearanceLib.o
	@$(CC) -shared -nostdlib -Wl,-z,separate-code -Wl,-z,max-page-size=4096 -Wl,-z,norelro -Wl,-Bsymbolic -Wl,-z,now -o $@ $<
$(BUILD_DIR)/lib/AppearanceLib.pef: $(BUILD_DIR)/lib/AppearanceLib.so scripts/elf2pef.pl
	@perl scripts/elf2pef.pl --import-lib InterfaceLib --name AppearanceLib --cfrg $(BUILD_DIR)/lib/AppearanceLib.cfrg $< $@

# UserHello: the first ring-3 program (tests/user/userhello.c), an LO64 PEF embedded in the kernel for the user-mode self-test
$(BUILD_DIR)/lib/UserHello.o: tests/user/userhello.c $(CFLAGS_STAMP)
	@mkdir -p $(BUILD_DIR)/lib
	@$(CC) $(LIB_CFLAGS) -c $< -o $@
$(BUILD_DIR)/lib/UserHello.so: $(BUILD_DIR)/lib/UserHello.o
	@$(CC) -shared -nostdlib -Wl,-z,separate-code -Wl,-z,max-page-size=4096 -Wl,-z,norelro -Wl,-Bsymbolic -Wl,-z,now -o $@ $<
$(BUILD_DIR)/lib/UserHello.pef: $(BUILD_DIR)/lib/UserHello.so scripts/elf2pef.pl
	@perl scripts/elf2pef.pl --import-lib InterfaceLib --name UserHello $< $@
$(OBJ_DIR)/userhello_blob.o: $(BUILD_DIR)/lib/UserHello.pef

# HelloWin: the smallest ring-3 application, proof for the launcher (`make SEED_HELLO=1` seeds it into Applications)
$(BUILD_DIR)/lib/HelloWin.o: tests/user/hellowin.c $(CFLAGS_STAMP)
	@mkdir -p $(BUILD_DIR)/lib
	@$(CC) $(LIB_CFLAGS) -c $< -o $@
$(BUILD_DIR)/lib/HelloWin.so: $(BUILD_DIR)/lib/HelloWin.o
	@$(CC) -shared -nostdlib -Wl,-z,separate-code -Wl,-z,max-page-size=4096 -Wl,-z,norelro -Wl,-Bsymbolic -Wl,-z,now -o $@ $<
$(BUILD_DIR)/lib/HelloWin.pef: $(BUILD_DIR)/lib/HelloWin.so scripts/elf2pef.pl
	@perl scripts/elf2pef.pl --import-lib InterfaceLib --name HelloWin $< $@
ifdef SEED_HELLO
$(OBJ_DIR)/hellowin_blob.o: $(BUILD_DIR)/lib/HelloWin.pef
endif

# SimpleText: the ring-3 application (src/Apps/SimpleTextApp), its fragment is the data fork of Applications/SimpleText
$(BUILD_DIR)/lib/SimpleTextApp.o: src/Apps/SimpleTextApp/simpletext_app.c $(CFLAGS_STAMP)
	@mkdir -p $(BUILD_DIR)/lib
	@$(CC) $(LIB_CFLAGS) -c $< -o $@
$(BUILD_DIR)/lib/SimpleTextApp.so: $(BUILD_DIR)/lib/SimpleTextApp.o
	@$(CC) -shared -nostdlib -Wl,-z,separate-code -Wl,-z,max-page-size=4096 -Wl,-z,norelro -Wl,-Bsymbolic -Wl,-z,now -o $@ $<
$(BUILD_DIR)/lib/SimpleText.pef: $(BUILD_DIR)/lib/SimpleTextApp.so scripts/elf2pef.pl
	@perl scripts/elf2pef.pl --import-lib InterfaceLib --name SimpleText $< $@
$(OBJ_DIR)/simpletext_blob.o: $(BUILD_DIR)/lib/SimpleText.pef

# SimpleText's resource fork (icons and bundle): copied from the local resources, or empty when they are not here
$(BUILD_DIR)/SimpleText.rsrc: FORCE
	@mkdir -p $(BUILD_DIR)
	@if [ -f resources/apps/SimpleText/SimpleText.icons.rsrc ]; then cmp -s resources/apps/SimpleText/SimpleText.icons.rsrc $@ || cp resources/apps/SimpleText/SimpleText.icons.rsrc $@; else : > $@; fi
# MacPaint: the ring-3 application (src/Apps/MacPaintApp), its fragment is the data fork of Applications/MacPaint
$(BUILD_DIR)/lib/MacPaintApp.o: src/Apps/MacPaintApp/macpaint_app.c $(CFLAGS_STAMP)
	@mkdir -p $(BUILD_DIR)/lib
	@$(CC) $(LIB_CFLAGS) -c $< -o $@
$(BUILD_DIR)/lib/MacPaintApp.so: $(BUILD_DIR)/lib/MacPaintApp.o
	@$(CC) -shared -nostdlib -Wl,-z,separate-code -Wl,-z,max-page-size=4096 -Wl,-z,norelro -Wl,-Bsymbolic -Wl,-z,now -o $@ $<
$(BUILD_DIR)/lib/MacPaint.pef: $(BUILD_DIR)/lib/MacPaintApp.so scripts/elf2pef.pl
	@perl scripts/elf2pef.pl --import-lib InterfaceLib --name MacPaint $< $@

# MacPaint's resource fork (icons and bundle), the same way
$(BUILD_DIR)/MacPaint.rsrc: FORCE
	@mkdir -p $(BUILD_DIR)
	@if [ -f resources/apps/MacPaint/MacPaint.icons.rsrc ]; then cmp -s resources/apps/MacPaint/MacPaint.icons.rsrc $@ || cp resources/apps/MacPaint/MacPaint.icons.rsrc $@; else : > $@; fi
$(OBJ_DIR)/simpletext_blob.o: $(BUILD_DIR)/SimpleText.rsrc $(BUILD_DIR)/MacPaint.rsrc $(BUILD_DIR)/lib/MacPaint.pef

# the About This Computer banner: PICT 128 in the System file (replaces the old branding)
$(BUILD_DIR)/about_logo.pict: resources/branding/lazarusos_logo.png scripts/mkpict.pl
	@mkdir -p $(BUILD_DIR)
	@perl scripts/mkpict.pl $< $@ 128

# The Virtio Audio Extension INIT: no icon art of its own - same type and creator (INIT/QEMU) as the Monitors one, so the same icon
$(BUILD_DIR)/virtio_audio.rsrc: scripts/mkrsrc.pl
	@mkdir -p $(BUILD_DIR)
	@perl scripts/mkrsrc.pl $@

# The Virtio Monitors Extension INIT: its icon comes from its own resource fork (BNDL + FREF + icon family)
$(BUILD_DIR)/virtio_monitors.rsrc: resources/icons/init_qemu.png scripts/mkbundle.pl scripts/mkrsrc.pl
	@mkdir -p $(BUILD_DIR)
	@perl scripts/mkbundle.pl $@ QEMU INIT resources/icons/init_qemu.png "Virtio Monitors Extension" >/dev/null

$(BUILD_DIR)/LazarusOS_Zinc.rsrc: scripts/mktheme.pl scripts/mkrsrc.pl
	@mkdir -p $(BUILD_DIR)
	@perl scripts/mktheme.pl $@ "LazarusOS Zinc" >/dev/null

$(BUILD_DIR)/Zinc_Sounds.rsrc: scripts/mksoundset.pl scripts/mkrsrc.pl
	@mkdir -p $(BUILD_DIR)
	@perl scripts/mksoundset.pl $@ "Zinc Sounds" >/dev/null

$(DISK_IMG): $(BUILD_DIR)/Zinc_Sounds.rsrc $(BUILD_DIR)/LazarusOS_Zinc.rsrc $(BUILD_DIR)/virtio_monitors.rsrc $(BUILD_DIR)/virtio_audio.rsrc efi $(ROM_BIN) $(KERNEL) $(RSRC_BIN) $(BUILD_DIR)/Strings_en.rsrc $(BUILD_DIR)/marble_purple.ppat $(BUILD_DIR)/pats/.stamp $(BUILD_DIR)/fref/.stamp $(BUILD_DIR)/menudef/.stamp $(BUILD_DIR)/windef/.stamp $(BUILD_DIR)/cdef/.stamp $(BUILD_DIR)/sunvars/.stamp $(BUILD_DIR)/str_20242.bin $(BUILD_DIR)/str_20241.bin $(BUILD_DIR)/str_20240.bin $(BUILD_DIR)/str_20238.bin $(BUILD_DIR)/about_logo.pict $(BUILD_DIR)/lib/AppearanceLib.pef scripts/mkdisk.pl scripts/mkhfsplus.pl scripts/mkrsrc.pl
	@mkdir -p $(BUILD_DIR)
	@perl scripts/mklabels_rsrc.pl $(BUILD_DIR)
	@perl scripts/mkdsat.pl $(BUILD_DIR)/dsat2.bin
	@perl scripts/mkfld.pl $(BUILD_DIR)
	@perl scripts/mkfmn2.pl $(BUILD_DIR)
	@perl scripts/mkdisk.pl efi/bootx86_64.efi $(KERNEL) $(ROM_BIN) $@ $(RSRC_BIN) $(BUILD_DIR)/Strings_en.rsrc $$(cat $(BUILD_DIR)/pats/args.txt) $$(cat $(BUILD_DIR)/fref/args.txt) $$(cat $(BUILD_DIR)/menudef/args.txt) $$(cat $(BUILD_DIR)/windef/args.txt) $$(cat $(BUILD_DIR)/cdef/args.txt) $$(cat $(BUILD_DIR)/sunvars/args.txt) "r:STR :-20242:Startup caption 1:$(BUILD_DIR)/str_20242.bin" "r:STR :-20241:Startup caption 2:$(BUILD_DIR)/str_20241.bin" "r:STR :-20240:Debugger Installed:$(BUILD_DIR)/str_20240.bin" "r:STR :-20238:Extensions Disabled:$(BUILD_DIR)/str_20238.bin" "r:PICT:128:LazarusOS:$(BUILD_DIR)/about_logo.pict" "x:AppearanceLib:$(BUILD_DIR)/lib/AppearanceLib.pef:$(BUILD_DIR)/lib/AppearanceLib.cfrg" "a:Theme Files/LazarusOS Zinc:pltn/tthm:$(BUILD_DIR)/LazarusOS_Zinc.rsrc" "a:Sound Sets/Zinc Sounds:tsnd/tthm:$(BUILD_DIR)/Zinc_Sounds.rsrc" "i:Virtio Monitors Extension:INIT/QEMU:$(BUILD_DIR)/virtio_monitors.rsrc" "i:Virtio Audio Extension:INIT/QEMU:$(BUILD_DIR)/virtio_audio.rsrc" "i:Soundblaster 16 Extension:INIT/QEMU:$(BUILD_DIR)/virtio_audio.rsrc" "r:ppat:128:Marble Purple:$(BUILD_DIR)/marble_purple.ppat" "r:ppat:16:Marble Purple:$(BUILD_DIR)/marble_purple.ppat" "r:PICT:-16506:Smiling Sun:$(BUILD_DIR)/startup_sun.pict" "r:DSAT:2:System Error:$(BUILD_DIR)/dsat2.bin" "r:STR#:-16505:Label names:$(BUILD_DIR)/labels_str.bin" "r:clut:-16505:Label colors:$(BUILD_DIR)/labels_clut.bin" "r:fld#:0:Folder descriptors:$(BUILD_DIR)/fld.bin" "r:nfd#:0:Nested folder descriptors:$(BUILD_DIR)/nfd.bin" "r:ufd#:0:User folder descriptors:$(BUILD_DIR)/ufd.bin" "r:fmn2:129:Finder menu:$(BUILD_DIR)/fmn2_129.bin" "r:fmn2:130:Finder menu:$(BUILD_DIR)/fmn2_130.bin" "r:fmn2:131:Finder menu:$(BUILD_DIR)/fmn2_131.bin" "r:fmn2:132:Finder menu:$(BUILD_DIR)/fmn2_132.bin" "r:fmn2:133:Finder menu:$(BUILD_DIR)/fmn2_133.bin" 

esp: $(DISK_IMG)
	@echo "✓ disk image ready: $(DISK_IMG)"

# One-command visual boot: builds loader + kernel + ESP, opens a QEMU window.
# Serial log (kernel console) goes to this terminal. Extra QEMU args: QEMU_FLAGS=...
qemu: run-efi

run-efi: esp
	@mkdir -p $(BUILD_DIR)
	@cp -n $(OVMF_VARS) $(BUILD_DIR)/OVMF_VARS.fd
	qemu-system-x86_64 -machine q35 -m 1024 -device virtio-gpu-pci,max_outputs=1 -vga none -serial stdio -name "LazarusOS" $(QEMU_FLAGS) \
		-audiodev pipewire,id=spk -machine pcspk-audiodev=spk \
		-device virtio-sound-pci,audiodev=spk -device sb16,audiodev=spk \
		-drive if=pflash,format=raw,readonly=on,file=$(OVMF_CODE) \
		-drive if=pflash,format=raw,file=$(BUILD_DIR)/OVMF_VARS.fd \
		-drive format=raw,file=$(DISK_IMG)

.PHONY: all clean iso run debug info check-exports check-tools help sd import-icons build-configurations

FORCE:
.PHONY: FORCE

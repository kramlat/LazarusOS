/* System 7.1 Kernel Main Entry Point */
#include "multiboot.h"
#include "Platform/PRAM.h"
/* No external font header needed - we'll define inline */

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include <limits.h>

/* Debug flag for serial menu commands - set to 1 to enable, 0 to disable */
#define DEBUG_SERIAL_MENU_COMMANDS 0

/* Include actual System 7.1 headers */
#include "../include/MacTypes.h"
#include "../include/QuickDraw/QuickDraw.h"
#include "../include/ResourceManager.h"
#include "../include/EventManager/EventTypes.h"  /* Include EventTypes first to define activeFlag */
#include "../include/EventManager/EventManager.h"
#include "../include/System71StdLib.h"                 /* for serial_printf & friends */
#include "../include/System/SystemLogging.h"
#include "../include/MenuManager/MenuManager.h"

/* Menu command dispatcher */
extern void DoMenuCommand(short menuID, short item);
#include "../include/DialogManager/DialogManager.h"
#include "../include/ControlManager/ControlManager.h"
#include "../include/ListManager/ListManager.h"
#include "../include/WindowManager/WindowManager.h"
#include "../include/TextEdit/TextEdit.h"
#include "../include/FontManager/FontManager.h"
#include "../include/PS2Controller.h"
#include "../include/FS/vfs.h"
#include "../include/MemoryMgr/MemoryManager.h"
#include "Platform/include/boot.h"

#ifdef ENABLE_GESTALT
#include "../include/Gestalt/Gestalt.h"
#endif
#include "../include/Resources/system7_resources.h"
#include "../include/TimeManager/TimeManager.h"
#include "../include/ExtensionManager/DefLoader.h"
#ifdef ENABLE_PROCESS_COOP
#include "../include/ProcessMgr/ProcessTypes.h"
#endif

#include "Platform/include/network.h"
#include "Platform/include/input.h"
#if defined(__x86_64__)
#include "Platform/x86_64/idt.h"
#include "Platform/x86_64/pic.h"
#include "Platform/x86_64/xhci.h"
#endif

/* Forward declaration for DispatchEvent (no header available yet) */
extern Boolean DispatchEvent(EventRecord* evt);

#include "../include/SystemInternal.h"

/* Forward declarations for static functions in this file */
static void process_serial_command(void);
uint32_t pack_color(uint8_t r, uint8_t g, uint8_t b);
static void console_putchar(char c);
static void console_puts(const char* str);
static void console_clear(void);
static void print_hex(uint32_t value);
static void parse_multiboot2(uint32_t magic, uint32_t* mb2_info);
static void init_system71(void);
static void run_performance_tests(void);
static void create_system71_windows(void);
void kernel_main(uint32_t magic, uint32_t* mb2_info);


/* Arrow cursor is already defined in Resources/system7_resources.h */

/* Multiboot2 header structures */


/* Serial port for debugging */
#define COM1 0x3F8

#include "Platform/include/io.h"

/* Serial functions are declared in System71StdLib.h */

/* Process serial commands for menu testing */
static void process_serial_command(void) __attribute__((unused));
static void process_serial_command(void) {
#if DEBUG_SERIAL_MENU_COMMANDS
    if (!serial_data_ready()) return;

    char cmd = serial_getchar();

    switch (cmd) {
        case 'm':  /* Activate menu with mouse click */
        case 'M':
            {
                serial_puts("\nSimulating menu click...\n");

                /* Simulate a click on the File menu (at x=50, y=10) */
                Point pt = { .v = 50, .h = 10 };
                long menuChoice = MenuSelect(pt);
                short menuID = (short)(menuChoice >> 16);
                short item = (short)(menuChoice & 0xFFFF);

                if (menuID && item) {
                    SYSTEM_LOG_DEBUG("Menu selection: menu %d, item %d\n", menuID, item);
                    DoMenuCommand(menuID, item);
                }
                DrawMenuBar();
            }
            break;

        case 'a':  /* Apple menu */
        case 'A':
            {
                serial_puts("\nSimulating Apple menu click...\n");
                Point pt = { .v = 20, .h = 10 };
                long menuChoice = MenuSelect(pt);
                short menuID = (short)(menuChoice >> 16);
                short item = (short)(menuChoice & 0xFFFF);

                if (menuID && item) {
                    SYSTEM_LOG_DEBUG("Menu selection: menu %d, item %d\n", menuID, item);
                    DoMenuCommand(menuID, item);
                }
                DrawMenuBar();
            }
            break;

#ifdef ENABLE_GESTALT
        case 'g':  /* Gestalt query */
        case 'G':
            {
                serial_puts("\nGestalt query - enter 4 characters: ");
                char selector[4];
                int i;
                for (i = 0; i < 4; i++) {
                    while (!serial_data_ready());
                    selector[i] = serial_getchar();
                    serial_putchar(selector[i]);
                }
                serial_puts("\n");

                OSType sel = FOURCC(selector[0], selector[1], selector[2], selector[3]);
                long value;
                OSErr err = Gestalt(sel, &value);

                if (err == noErr) {
                    serial_puts("Result: 0x");
                    print_hex(value);
                    serial_puts("\n");
                } else if (err == gestaltUnknownErr) {
                    serial_puts("Selector not found\n");
                } else {
                    SYSTEM_LOG_DEBUG("Error: %d\n", err);
                }
            }
            break;
#endif

        case 'f':  /* File menu */
        case 'F':
            {
                serial_puts("\nSimulating File menu click...\n");
                Point pt = { .v = 50, .h = 10 };
                long menuChoice = MenuSelect(pt);
                short menuID = (short)(menuChoice >> 16);
                short item = (short)(menuChoice & 0xFFFF);

                if (menuID && item) {
                    SYSTEM_LOG_DEBUG("Menu selection: menu %d, item %d\n", menuID, item);
                    DoMenuCommand(menuID, item);
                }
                DrawMenuBar();
            }
            break;

        case 'k':  /* Test MenuKey with various keys */
        case 'K':
            {
                serial_puts("\nTesting MenuKey - enter command key: ");
                char key = serial_getchar();
                serial_putchar(key);
                serial_puts("\n");

                long menuChoice = MenuKey(key);
                short menuID = (short)(menuChoice >> 16);
                short item = (short)(menuChoice & 0xFFFF);

                if (menuID && item) {
                    SYSTEM_LOG_DEBUG("MenuKey found: menu %d, item %d for key '%c'\n", menuID, item, key);
                    DoMenuCommand(menuID, item);
                } else {
                    SYSTEM_LOG_DEBUG("No menu command for key '%c'\n", key);
                }
            }
            break;

        case 'h':  /* Help */
        case 'H':
        case '?':
            serial_puts("\n=== Serial Menu Test Commands ===\n");
            serial_puts("m/M - Simulate click on File menu\n");
            serial_puts("a/A - Simulate click on Apple menu\n");
            serial_puts("f/F - Simulate click on File menu\n");
            serial_puts("k/K - Test MenuKey (prompts for key)\n");
            serial_puts("h/H/? - Show this help\n");
            serial_puts("================================\n\n");
            break;

        case '\r':
        case '\n':
            /* Ignore newlines */
            break;

        default:
            SYSTEM_LOG_DEBUG("Unknown command '%c' (0x%02x). Press 'h' for help.\n", cmd, cmd);
            break;
    }
#endif /* DEBUG_SERIAL_MENU_COMMANDS */
}

#if defined(__x86_64__)
/* VGA text mode for early output (x86 only) */
static uint16_t* vga_buffer = (uint16_t*)0xB8000;
static size_t vga_row = 0;
static size_t vga_col = 0;
static const size_t VGA_WIDTH = 80;
static const size_t VGA_HEIGHT = 25;
static const uint8_t VGA_COLOR = 0x0F; /* White on black */
#endif

/* Framebuffer for graphics mode */
/* Framebuffer globals - accessible by Finder and other subsystems */
void* framebuffer = NULL;
uint32_t fb_width = 0;
uint32_t fb_height = 0;
uint32_t desk_width = 0;   /* the whole desktop: the main screen plus any extra monitor (ROM keeps its own copy) */
uint32_t desk_height = 0;
uint32_t fb_pitch = 0;
uint8_t fb_bpp = 0;
uint8_t fb_red_pos = 0;
uint8_t fb_red_size = 0;
uint8_t fb_green_pos = 0;
uint8_t fb_green_size = 0;
uint8_t fb_blue_pos = 0;
uint8_t fb_blue_size = 0;

/* System memory globals */
uint32_t g_total_memory_kb = 8 * 1024;  /* Default 8MB if not detected */

/* QuickDraw globals structure */
#if !defined(__x86_64__)
QDGlobals qd;     /* on x86_64 QuickDraw's globals live in the Toolbox ROM */
#else
extern QDGlobals qd;
#endif

/* Pack RGB color according to framebuffer format */
uint32_t pack_color(uint8_t r, uint8_t g, uint8_t b) {
    uint32_t color = 0;

    /* If we have no color info, assume standard RGB */
    if (fb_red_size == 0 && fb_green_size == 0 && fb_blue_size == 0) {
        /* Default to standard 0x00RRGGBB format */
        return (uint32_t)r << 16 | (uint32_t)g << 8 | (uint32_t)b;
    }

    /* Shift color components to their positions */
    color |= ((uint32_t)(r >> (8 - fb_red_size)) << fb_red_pos);
    color |= ((uint32_t)(g >> (8 - fb_green_size)) << fb_green_pos);
    color |= ((uint32_t)(b >> (8 - fb_blue_size)) << fb_blue_pos);

    return color;
}

/* Icon types */
#define ICON_TRASH 1

/* Forward declarations */
void draw_text_string(uint32_t x, uint32_t y, const char* text, uint32_t color);
void draw_apple_logo(uint32_t x, uint32_t y, uint32_t color);
void draw_window(uint32_t x, uint32_t y, uint32_t width, uint32_t height, const char* title);
void draw_rect(uint32_t x, uint32_t y, uint32_t width, uint32_t height, uint32_t color);
void draw_icon(uint32_t x, uint32_t y, int icon_type);

/* Early console output */
__attribute__((unused))
static void console_putchar(char c) {
#if defined(__x86_64__)
    /* Disable console output when in graphics mode to prevent corruption */
    if (framebuffer != NULL) {
        return;
    }

    if (c == '\n') {
        vga_col = 0;
        vga_row++;
        if (vga_row >= VGA_HEIGHT) {
            vga_row = 0;
        }
        return;
    }

    size_t index = vga_row * VGA_WIDTH + vga_col;
    vga_buffer[index] = (uint16_t)c | ((uint16_t)VGA_COLOR << 8);

    vga_col++;
    if (vga_col >= VGA_WIDTH) {
        vga_col = 0;
        vga_row++;
        if (vga_row >= VGA_HEIGHT) {
            vga_row = 0;
        }
    }
#else
    (void)framebuffer;
    serial_putchar(c);
#endif
}

static void console_puts(const char* str) {
#if defined(__x86_64__)
    while (*str) {
        console_putchar(*str++);
    }
#else
    serial_puts(str);
#endif
}

static void console_clear(void) {
#if defined(__x86_64__)
    for (size_t y = 0; y < VGA_HEIGHT; y++) {
        for (size_t x = 0; x < VGA_WIDTH; x++) {
            size_t index = y * VGA_WIDTH + x;
            vga_buffer[index] = ' ' | ((uint16_t)VGA_COLOR << 8);
        }
    }
    vga_row = 0;
    vga_col = 0;
#else
    serial_puts("\n");
#endif
}


/* Helper to print hex values */
static void print_hex(uint32_t value) {
    const char* hex = "0123456789ABCDEF";
    serial_puts("0x");
    for (int i = 7; i >= 0; i--) {
        serial_putchar(hex[(value >> (i * 4)) & 0xF]);
    }
}

/* Parse Multiboot2 info */
__attribute__((unused))
static void parse_multiboot2(uint32_t magic, uint32_t* mb2_info) {
    if (magic != MULTIBOOT2_BOOTLOADER_MAGIC) {
        console_puts("Error: Invalid Multiboot2 magic! Got: ");
        print_hex(magic);
        console_puts("\n");
        serial_puts("Error: Invalid Multiboot2 magic! Got: ");
        serial_print_hex(magic);
        serial_puts("\n");
        return;
    }

    console_puts("Multiboot2 detected\n");
    serial_puts("Multiboot2 detected\n");

    /* Get total size */
    uint32_t total_size = *mb2_info;
    console_puts("Multiboot2 info size: ");
    print_hex(total_size);
    console_puts("\n");
    serial_puts("Multiboot2 info size: ");
    serial_print_hex(total_size);
    serial_puts("\n");

    /* Skip the size field */
    struct multiboot_tag* tag = (struct multiboot_tag*)((uint8_t*)mb2_info + 8);

    while (tag->type != MULTIBOOT_TAG_TYPE_END) {
        console_puts("Tag type: ");
        print_hex(tag->type);
        console_puts(" size: ");
        print_hex(tag->size);
        console_puts("\n");

        serial_puts("Tag type: ");
        serial_print_hex(tag->type);
        serial_puts(" size: ");
        serial_print_hex(tag->size);
        serial_puts("\n");

        switch (tag->type) {
            case MULTIBOOT_TAG_TYPE_BASIC_MEMINFO:
                {
                    struct multiboot_tag_basic_meminfo* mem_tag =
                        (struct multiboot_tag_basic_meminfo*)tag;

                    /* Total memory = lower (up to 640KB) + upper (above 1MB) */
                    g_total_memory_kb = mem_tag->mem_lower + mem_tag->mem_upper;

                    serial_puts("Memory detected:\n");
                    serial_puts("  Lower: ");
                    serial_print_hex(mem_tag->mem_lower);
                    serial_puts(" KB\n");
                    serial_puts("  Upper: ");
                    serial_print_hex(mem_tag->mem_upper);
                    serial_puts(" KB\n");
                    serial_puts("  Total: ");
                    serial_print_hex(g_total_memory_kb);
                    serial_puts(" KB\n");
                }
                break;

            case MULTIBOOT_TAG_TYPE_CMDLINE:
                {
                    struct multiboot_tag_string* cmdline_tag =
                        (struct multiboot_tag_string*)tag;
                    extern const char* g_boot_cmdline;
                    g_boot_cmdline = cmdline_tag->string;
                    serial_puts("Command line: ");
                    serial_puts(cmdline_tag->string);
                    serial_puts("\n");
                }
                break;

            case MULTIBOOT_TAG_TYPE_FRAMEBUFFER:
                {
                    struct multiboot_tag_framebuffer* fb_tag =
                        (struct multiboot_tag_framebuffer*)tag;

                    /* Map framebuffer address properly */
                    if (fb_tag->framebuffer_addr < 0x100000000ULL) {
                        /* 32-bit address, use directly */
                        framebuffer = (uint32_t*)(uintptr_t)fb_tag->framebuffer_addr;
                    } else {
                        /* 64-bit address, need to handle differently */
                        framebuffer = (uint32_t*)(uintptr_t)fb_tag->framebuffer_addr;
                        serial_puts("WARNING: 64-bit framebuffer address!\n");
                    }
                    fb_width = fb_tag->framebuffer_width;
                    fb_height = fb_tag->framebuffer_height;
                    fb_pitch = fb_tag->framebuffer_pitch;
                    fb_bpp = fb_tag->framebuffer_bpp;

                    /* Store color field positions and sizes */
                    fb_red_pos = fb_tag->framebuffer_red_field_position;
                    fb_red_size = fb_tag->framebuffer_red_mask_size;
                    fb_green_pos = fb_tag->framebuffer_green_field_position;
                    fb_green_size = fb_tag->framebuffer_green_mask_size;
                    fb_blue_pos = fb_tag->framebuffer_blue_field_position;
                    fb_blue_size = fb_tag->framebuffer_blue_mask_size;

                    console_puts("Framebuffer found!\n");
                    console_puts("  Address: ");
                    print_hex((uint32_t)(uintptr_t)framebuffer);
                    console_puts("\n  Width: ");
                    print_hex(fb_width);
                    console_puts("\n  Height: ");
                    print_hex(fb_height);
                    console_puts("\n  Pitch: ");
                    print_hex(fb_pitch);
                    console_puts("\n  BPP: ");
                    print_hex(fb_tag->framebuffer_bpp);
                    console_puts("\n  Type: ");
                    print_hex(fb_tag->framebuffer_type);
                    console_puts("\n");

                    serial_puts("Framebuffer found!\n");
                    serial_puts("  Address: ");
                    serial_print_hex((uint32_t)(uintptr_t)framebuffer);
                    serial_puts("\n  Width: ");
                    serial_print_hex(fb_width);
                    serial_puts("\n  Height: ");
                    serial_print_hex(fb_height);
                    serial_puts("\n  Pitch: ");
                    serial_print_hex(fb_pitch);
                    serial_puts("\n  BPP: ");
                    serial_print_hex(fb_tag->framebuffer_bpp);
                    serial_puts("\n  Type: ");
                    serial_print_hex(fb_tag->framebuffer_type);
                    serial_puts("\n");

                    if (fb_tag->framebuffer_type == MULTIBOOT_FRAMEBUFFER_TYPE_RGB) {
                        console_puts("  RGB mode:\n");
                        console_puts("    Red pos: ");
                        print_hex(fb_tag->framebuffer_red_field_position);
                        console_puts(" size: ");
                        print_hex(fb_tag->framebuffer_red_mask_size);
                        console_puts("\n    Green pos: ");
                        print_hex(fb_tag->framebuffer_green_field_position);
                        console_puts(" size: ");
                        print_hex(fb_tag->framebuffer_green_mask_size);
                        console_puts("\n    Blue pos: ");
                        print_hex(fb_tag->framebuffer_blue_field_position);
                        console_puts(" size: ");
                        print_hex(fb_tag->framebuffer_blue_mask_size);
                        console_puts("\n");

                        serial_puts("  RGB mode:\n");
                        serial_puts("    Red pos: ");
                        serial_print_hex(fb_tag->framebuffer_red_field_position);
                        serial_puts(" size: ");
                        serial_print_hex(fb_tag->framebuffer_red_mask_size);
                        serial_puts("\n    Green pos: ");
                        serial_print_hex(fb_tag->framebuffer_green_field_position);
                        serial_puts(" size: ");
                        serial_print_hex(fb_tag->framebuffer_green_mask_size);
                        serial_puts("\n    Blue pos: ");
                        serial_print_hex(fb_tag->framebuffer_blue_field_position);
                        serial_puts(" size: ");
                        serial_print_hex(fb_tag->framebuffer_blue_mask_size);
                        serial_puts("\n");
                    }
                }
                break;
        }

        /* Move to next tag (aligned to 8 bytes) */
        tag = (struct multiboot_tag*)((uint8_t*)tag + ((tag->size + 7) & ~7));
    }
}


/* External System 7.1 component initialization functions */
extern void InitMemoryManager(void);
extern void InitResourceManager(void);

#ifdef ENABLE_RESOURCES
#include "ResourceMgr/ResourceMgr.h"
#endif
extern void InitGraf(void *globalPtr);
extern void InitFonts(void);
extern void InitWindows(void);
extern void InitMenus(void);
extern void InitDialogs(ResumeProcPtr resumeProc);
extern void InitListManager(void);
extern void InitControlManager_Sys7(void);
extern SInt16 InitEvents(SInt16 numEvents);

/* Window Manager functions */
extern WindowPtr NewWindow(void* wStorage, const Rect* boundsRect,
                          ConstStr255Param title, Boolean visible,
                          short procID, WindowPtr behind, Boolean goAwayFlag,
                          long refCon);
extern void SetPort(GrafPtr port);
extern void ShowWindow(WindowPtr window);
extern void SelectWindow(WindowPtr window);
extern void DrawControls(WindowPtr window);
extern void DrawGrowIcon(WindowPtr window);

/* Menu Manager functions */
extern MenuHandle NewMenu(short menuID, ConstStr255Param menuTitle);
extern void AppendMenu(MenuHandle menu, ConstStr255Param data);
extern void InsertMenu(MenuHandle menu, short beforeID);
extern void DrawMenuBar(void);

/* Event Manager functions */
/* GetNextEvent, EventAvail declared in EventManager.h */
extern void SystemTask(void);

/* Finder functions */
extern OSErr InitializeFinder(void);
extern void FinderEventLoop(void);
extern OSErr CleanUpDesktop(void);
extern void DrawDesktop(void);

#ifdef TM_SMOKE_TEST
/* Time Manager test callback */
static struct TMTask gHelloTimer;
static void tm_hello(struct TMTask *t) {
    serial_puts("[TM] Hello from timer!\n");
}
#endif

/* Initialize System 7.1 subsystems */
static void init_system71(void) {
    serial_puts("Initializing System 7.1 subsystems...\n");

    /* Initialize in proper System 7.1 order per Inside Macintosh */

    /* Memory Manager - foundation of everything */
    InitMemoryManager();
    serial_puts("  Memory Manager initialized\n"); { extern void BootScreen_Progress(int); BootScreen_Progress(10); }

    /* Time Manager - low-level timing services */
    OSErr tmErr = InitTimeManager();
    if (tmErr == noErr) {
        serial_puts("  Time Manager initialized\n"); { extern void BootScreen_Progress(int); BootScreen_Progress(16); }

#ifdef ENABLE_PROCESS_COOP
        /* Process Manager cooperative scheduling */
        Proc_Init();
        Event_InitQueue();
        serial_puts("  ProcessMgr (coop) + Event queue initialized\n");
#endif

#ifdef ENABLE_SCRAP
        /* Initialize ScrapManager after ProcessMgr */
        extern void Scrap_Zero(void);
        Scrap_Zero();
        serial_puts("  ScrapManager initialized\n");
#ifdef SCRAP_SELFTEST
        serial_puts("  About to run Scrap self-test\n");
        extern void Scrap_RunSelfTest(void);
        Scrap_RunSelfTest();
        serial_puts("  Scrap self-test complete\n");
#endif
#endif

        /* Smoke test: schedule a timer */
        #ifdef TM_SMOKE_TEST
        InsTime(&gHelloTimer);
        gHelloTimer.tmAddr = (Ptr)tm_hello;
        gHelloTimer.tmCount = 0;
        gHelloTimer.qType = 0; /* one-shot */
        PrimeTime(&gHelloTimer, 2000); /* 2ms */
        serial_puts("  [TM] Test timer scheduled for 2ms\n");
        #endif
    } else {
        serial_puts("  Time Manager init FAILED\n");
    }

    /* Gestalt Manager - must be after Memory Manager, before other subsystems query */
#ifdef ENABLE_GESTALT
    {
        extern void Gestalt_SetInitBit(int bit);

        OSErr err = Gestalt_Init();
        if (err == noErr) {
            serial_puts("  Gestalt Manager initialized\n"); { extern void BootScreen_Progress(int); BootScreen_Progress(22); }

            /* Mark Memory Manager as initialized */
            Gestalt_SetInitBit(0);  /* kGestaltInitBit_MemoryMgr */

            /* Mark Time Manager as initialized if it was successful */
            if (tmErr == noErr) {
                Gestalt_SetInitBit(1);  /* kGestaltInitBit_TimeMgr */
            }
        } else {
            serial_puts("  Gestalt Manager init FAILED\n");
        }
    }
#endif

    /* Resource Manager - needed for loading resources */
    InitResourceManager();
    serial_puts("  Resource Manager initialized\n");
    {   /* DSAT 2: the System Error alert, copied now so a crash never has to look it up */
        extern void SysError_SetDSAT(const void* data, uint32_t size);
        Handle dsat = GetResource('DSAT', 2);
        if (dsat) { SysError_SetDSAT(*dsat, (uint32_t)GetHandleSize(dsat)); serial_puts("  DSAT 2 (System Error alert) loaded\n"); }
    } { extern void BootScreen_Progress(int); BootScreen_Progress(30); }

    /* Locale Manager - internationalization support */
    {
        extern OSErr InitLocaleManager(void);
        OSErr locErr = InitLocaleManager();
        if (locErr == noErr) {
            serial_puts("  Locale Manager initialized\n");
        } else {
            serial_puts("  Locale Manager init FAILED (non-fatal)\n");
        }
    }

#ifdef ENABLE_GESTALT
    /* Mark Resource Manager as initialized */
    extern void Gestalt_SetInitBit(int bit);
    Gestalt_SetInitBit(2);  /* kGestaltInitBit_ResourceMgr */
#endif

    /* Shift held through stage 2 = Extensions Off (the emergency boot): none of the extension types below load */
    { extern void BootKeys_LatchExtensions(void); extern bool BootKeys_ExtensionsOff(void); extern void BootScreen_ExtensionsOff(void);
      BootKeys_LatchExtensions();
      if (BootKeys_ExtensionsOff()) { BootScreen_ExtensionsOff(); serial_puts("  Shift held: Extensions Off\n"); } }

    /* Extension Manager - loads INIT resources and system extensions */
#ifdef ENABLE_EXTENSIONS
    {
        extern bool BootKeys_ExtensionsOff(void);
        const bool extsOff = BootKeys_ExtensionsOff();
        extern OSErr ExtensionManager_Initialize(void);
        extern SInt16 ExtensionManager_ScanForExtensions(Boolean rescan);
        extern OSErr ExtensionManager_LoadAllExtensions(void);
        extern OSErr CDEFLoader_Initialize(void);
        extern SInt16 CDEFLoader_LoadAllCDEFs(void);
        extern OSErr ControlPanelManager_Initialize(void);
        extern SInt16 ControlPanelManager_ScanForControlPanels(Boolean rescan);

        OSErr extErr = extsOff ? -1 : ExtensionManager_Initialize();     /* Extensions Off: no INIT, GBLY or appe */
        if (extsOff) serial_puts("  Extensions Off: INIT/GBLY/appe not loaded\n");
        else if (extErr == noErr) {
            serial_puts("  Extension Manager initialized\n");

            /* Scan for INIT resources */
            SInt16 found = ExtensionManager_ScanForExtensions(false);
            if (found > 0) {
                serial_printf("  Found %d extension resources\n", found);

                /* Load all discovered extensions in priority order */
                extErr = ExtensionManager_LoadAllExtensions();
                if (extErr == noErr) {
                    extern SInt16 ExtensionManager_GetActiveCount(void);
                    SInt16 active = ExtensionManager_GetActiveCount();
                    serial_printf("  Loaded %d active extensions\n", active);
                } else {
                    serial_printf("  WARNING: Extension loading failed with error %d\n", extErr);
                }
            } else {
                serial_puts("  No extension resources found\n");
            }
        } else {
            serial_printf("  WARNING: Extension Manager initialization failed with error %d\n", extErr);
        }

        /* CDEF Loader - loads Control Definition resources */
        extErr = CDEFLoader_Initialize();
        if (extErr == noErr) {
            serial_puts("  CDEF Loader initialized\n");

            /* Load all CDEF resources */
            SInt16 cdefLoaded = CDEFLoader_LoadAllCDEFs();
            if (cdefLoaded > 0) {
                serial_printf("  Loaded %d CDEF resources\n", cdefLoaded);
            } else {
                serial_puts("  No CDEF resources found\n");
            }
        } else {
            serial_printf("  WARNING: CDEF Loader initialization failed with error %d\n", extErr);
        }

        /* Control Panel Manager - discovers and manages control panels */
        extErr = extsOff ? -1 : ControlPanelManager_Initialize();        /* Extensions Off: no cdev or APPC */
        if (extsOff) serial_puts("  Extensions Off: control panels not loaded\n");
        else if (extErr == noErr) {
            serial_puts("  Control Panel Manager initialized\n");

            /* Scan for control panel resources */
            SInt16 cpanels = ControlPanelManager_ScanForControlPanels(false);
            if (cpanels > 0) {
                serial_printf("  Found %d control panels\n", cpanels);
            } else {
                serial_puts("  No control panels found\n");
            }
        } else {
            serial_printf("  WARNING: Control Panel Manager initialization failed with error %d\n", extErr);
        }

        /* DRVR Loader - loads device driver resources */
        extern OSErr DRVRLoader_Initialize(void);
        extern SInt16 DRVRLoader_LoadAllDrivers(void);
        extErr = DRVRLoader_Initialize();
        if (extErr == noErr) {
            serial_puts("  DRVR Loader initialized\n");

            /* Load all device drivers */
            SInt16 drvrsLoaded = DRVRLoader_LoadAllDrivers();
            if (drvrsLoaded > 0) {
                serial_printf("  Loaded %d device drivers\n", drvrsLoaded);
            } else {
                serial_puts("  No device drivers found\n");
            }
        } else {
            serial_printf("  WARNING: DRVR Loader initialization failed with error %d\n", extErr);
        }

        /* FKEY Loader - loads function key resources */
        extern OSErr FKEYLoader_Initialize(void);
        extern SInt16 FKEYLoader_LoadAllFKEYs(void);
        extErr = FKEYLoader_Initialize();
        if (extErr == noErr) {
            serial_puts("  FKEY Loader initialized\n");

            /* Load all function keys */
            SInt16 fkeysLoaded = FKEYLoader_LoadAllFKEYs();
            if (fkeysLoaded > 0) {
                serial_printf("  Loaded %d function key resources\n", fkeysLoaded);
            } else {
                serial_puts("  No function key resources found\n");
            }
        } else {
            serial_printf("  WARNING: FKEY Loader initialization failed with error %d\n", extErr);
        }

        /* Definition Loader - loads WDEF, LDEF, MDEF resources */
        extern OSErr DefLoader_Initialize(void);
        extern SInt16 DefLoader_LoadAllDefinitions(ResType defType);
        extErr = DefLoader_Initialize();
        if (extErr == noErr) {
            serial_puts("  Definition Loader initialized\n");

            /* Load window definitions */
            SInt16 wdefsLoaded = DefLoader_LoadAllDefinitions(WDEF_TYPE);
            if (wdefsLoaded > 0) {
                serial_printf("  Loaded %d WDEF resources\n", wdefsLoaded);
            }

            /* Load list definitions */
            SInt16 ldefsLoaded = DefLoader_LoadAllDefinitions(LDEF_TYPE);
            if (ldefsLoaded > 0) {
                serial_printf("  Loaded %d LDEF resources\n", ldefsLoaded);
            }

            /* Load menu definitions */
            SInt16 mdefsLoaded = DefLoader_LoadAllDefinitions(MDEF_TYPE);
            if (mdefsLoaded > 0) {
                serial_printf("  Loaded %d MDEF resources\n", mdefsLoaded);
            }

            /* Our own menu definitions (MBDF 0, MDEF 0) are data records in the System file */
            extern int MenuDef_LoadFromSystem(void);
            MenuDef_LoadFromSystem();
            extern int WindowDef_LoadFromSystem(void);      /* ... and so are the window definitions (WDEF 0, WDEF 1) */
            WindowDef_LoadFromSystem();
            extern int ControlDef_LoadFromSystem(void);     /* ... and the control definitions (CDEF 0, 1, 8) */
            ControlDef_LoadFromSystem();

            if (wdefsLoaded == 0 && ldefsLoaded == 0 && mdefsLoaded == 0) {
                serial_puts("  No definition resources found\n");
            }
        } else {
            serial_printf("  WARNING: Definition Loader initialization failed with error %d\n", extErr);
        }
    }
#endif

#ifdef ENABLE_RESOURCES
    /* Resource Manager smoke test */
    {
        extern void serial_puts(const char*);
        OSErr err;
        Handle h;

        /* Try to load a PAT resource */
        h = GetResource('PAT ', 1);
        err = ResError();
        if (h && err == noErr) {
            serial_puts("[ResourceMgr] PAT 1 loaded successfully\n");
            ReleaseResource(h);
        } else {
            serial_puts("[ResourceMgr] PAT 1 load FAILED\n");
        }

        /* Try to load a ppat resource */
        h = GetResource('ppat', 100);
        err = ResError();
        if (h && err == noErr) {
            serial_puts("[ResourceMgr] ppat 100 loaded successfully\n");
            ReleaseResource(h);
        } else {
            serial_puts("[ResourceMgr] ppat 100 load FAILED\n");
        }

        /* Try non-existent resource to test error handling */
        h = GetResource('MENU', 256);
        err = ResError();
        if (err == resNotFound) {
            serial_puts("[ResourceMgr] MENU 256 correctly returned resNotFound\n");
        } else {
            serial_puts("[ResourceMgr] MENU 256 unexpected result\n");
        }
    }
#endif

    /* QuickDraw - graphics foundation */
    InitGraf(&qd.thePort);
    serial_puts("  QuickDraw initialized\n"); { extern void BootScreen_Progress(int); BootScreen_Progress(45); }

    /* Font Manager */
    InitFonts();
    serial_puts("  Font Manager initialized\n"); { extern void BootScreen_Progress(int); BootScreen_Progress(52); }

    /* Window Manager */
    InitWindows();
    serial_puts("  Window Manager initialized\n"); { extern void BootScreen_Progress(int); BootScreen_Progress(58); }

    /* Menu Manager */
    InitMenus();
    serial_puts("  Menu Manager initialized\n"); { extern void BootScreen_Progress(int); BootScreen_Progress(64); }

    /* Menu Bits Pool - prevents heap fragmentation from menu operations */
    extern OSErr MenuBitsPool_Init(SInt16 numBuffers, SInt32 bufferSize);
    MenuBitsPool_Init(4, 160 * 1024);  /* 4 buffers × 160KB = 640KB pool */
    serial_puts("  Menu Bits Pool initialized (4 × 160KB buffers)\n");


    /* Storage HAL (ATA/IDE Driver) */
    extern OSErr hal_storage_init(void);
    serial_puts("  Initializing storage subsystem...\n");
    OSErr ata_err = hal_storage_init();
    if (ata_err != noErr) {
        serial_puts("  WARNING: Storage initialization failed\n");
    } else {
        serial_puts("  Storage subsystem initialized\n");
    }

    /* Virtual File System */
    VFS_Init();
    serial_puts("  Virtual File System initialized\n"); { extern void BootScreen_Progress(int); BootScreen_Progress(72); }

    /* Mount boot volume */
    if (VFS_MountBootVolume("LazarusOS Root")) {
        serial_puts("  Boot volume 'LazarusOS Root' mounted\n");

        /* Initialize trash system for boot volume */
        extern bool Trash_Init(void);
        extern bool Trash_OnVolumeMount(uint32_t vref);
        Trash_Init();
        Trash_OnVolumeMount(1);  /* Boot volume is always vRef 1 */
        {
            extern bool VFS_EnsureDesktopFolder(uint32_t vref, uint32_t* outDir);
            uint32_t desktopDir = 0;
            VFS_EnsureDesktopFolder(1, &desktopDir);
        }
        serial_puts("  Trash system initialized\n");

        /* The root of the volume is built into the on-disk catalog, but the
         * System Folder's contents go in the RAM overlay - the hand-built
         * catalog leaf node has no room left. */
        extern bool VFS_PopulateSystemFolder(void);
        if (VFS_PopulateSystemFolder()) {
            serial_puts("  System Folder populated\n");
            /* APPC and cdev files in Control Panels are picked up as control panels */
            extern int Cdev_ScanControlPanels(void);
            Cdev_ScanControlPanels();
            extern int ControlStrip_ScanModulesFolder(void);
            ControlStrip_ScanModulesFolder();       /* the Control Strip's modules: 'sdev' files in Control Strip Modules */
        }

        {
            extern bool VFS_SeedSampleDocuments(void);
            if (VFS_SeedSampleDocuments()) {
                serial_puts("  Sample documents given their text\n");
            }
        }

        /* Shared libraries: the loader's copies of System Folder:Extensions go into the file system, then
         * the Code Fragment Manager connects each one from its file. */
        {
            extern void CFM_SeedBootExtensions(void); extern void CFM_LoadExtensions(void); extern void CFM_RegisterToolkitLibraries(void);
            CFM_RegisterToolkitLibraries();                  /* InterfaceLib and the ROM's own library list, before anything imports them */
            CFM_SeedBootExtensions();
            { extern void PRAM_Init(void); PRAM_Init(); }                   /* parameter RAM from the firmware's NVRAM, before anything reads a setting */
            { extern int VirtioGpu_Probe(void); extern bool BootKeys_ExtensionsOff(void); extern void DM_Init(void); extern int CFM_ExtensionPresent(const char*, unsigned);
              if (!BootKeys_ExtensionsOff() && CFM_ExtensionPresent("Virtio Monitors Extension", 0x494E4954u /* INIT */)) VirtioGpu_Probe(); else serial_puts("virtio-gpu: Virtio Monitors Extension not loaded\n");
              DM_Init();
              { extern int VirtioSnd_Probe(void);
                extern void SoundBackend_RegisterVirtio(void); extern void SoundBackend_RegisterSB16(void);
                if (!BootKeys_ExtensionsOff() && CFM_ExtensionPresent("Virtio Audio Extension", 0x494E4954u /* INIT */) && VirtioSnd_Probe())
                    SoundBackend_RegisterVirtio();                        /* the Virtio Audio Extension: virtio only */
                if (!BootKeys_ExtensionsOff() && CFM_ExtensionPresent("Soundblaster 16 Extension", 0x494E4954u /* INIT */))
                    SoundBackend_RegisterSB16(); } }              /* the Soundblaster 16 Extension: the SB16, only when its file is there */
            {   /* the saved sound settings: system volume and alert sound (Monitors & Sound) */
              extern long SetSysBeepVolume(long); extern void SoundManager_SetAlertEffect(int);
              unsigned vol = PRAM_GetByte(kPramVolume), alert = PRAM_GetByte(kPramAlertSound);
              if (vol <= 7) SetSysBeepVolume((long)vol);
              if (alert < 9) SoundManager_SetAlertEffect((int)(1 + alert)); }
            { extern bool Wallpaper_Restore(void); extern void BootScreen_ShowWallpaper(void);          /* the saved wallpaper goes behind the startup card */
              if (Wallpaper_Restore()) BootScreen_ShowWallpaper(); }
            { extern void CFM_ShowBootIcons(void); extern bool BootKeys_ExtensionsOff(void); if (!BootKeys_ExtensionsOff()) CFM_ShowBootIcons(); }
            CFM_LoadExtensions();
            /* the first library, in use: AppearanceLib's GetThemeMetric, called through the fragment */
            extern int GetSharedLibrary(const char*, unsigned, unsigned, int*, void**, char*);
            extern int FindSymbol(int, const char*, void**, unsigned char*);
            int id = 0; void* fn = NULL; char m[256];
            if (GetSharedLibrary("AppearanceLib", 0x4C4F3634u, 0, &id, NULL, m) == 0 && FindSymbol(id, "GetThemeMetric", &fn, NULL) == 0) {
                int v = -1; int rc = ((int (*)(unsigned, int*))fn)(21 /* kThemeMetricTabHeight */, &v);
                { char b[96]; snprintf(b, sizeof b, "CFM: AppearanceLib GetThemeMetric(tab height) = %d (rc %d)\n", v, rc); serial_puts(b); }
            }

            /* Ring 3: the self-test runs one small fragment in its own address space - once to speak, and three
             * times to touch what it must not (a fault ends that process, never the system). */
            {
                extern int UserMode_RunFragment(const void*, uint32_t, long);
                extern const char userhello_pef[], userhello_pef_end[];
                static const char* const what[] = { "hello", "read kernel (high)", "read kernel (low)", "write read-only page", "bad pointer to DebugStr", "execute the stack", "write own code", "write constant data", "ordinary writes" };
                for (long mode = 0; mode < 9; mode++) {
                    int st = UserMode_RunFragment(userhello_pef, (uint32_t)(userhello_pef_end - userhello_pef), mode);
                    char b[96]; snprintf(b, sizeof b, "USER: test %ld (%s) -> status %d\n", mode, what[mode], st); serial_puts(b);
                }
                { int st = UserMode_RunFragment(userhello_pef, (uint32_t)(userhello_pef_end - userhello_pef), 11); char b[64]; snprintf(b, sizeof b, "USER: test 11 (file manager) -> %d items\n", st); serial_puts(b); }
                { int st = UserMode_RunFragment(userhello_pef, (uint32_t)(userhello_pef_end - userhello_pef), 17); char b[64]; snprintf(b, sizeof b, "USER: test 17 (threads) -> mask %d of 127\n", st); serial_puts(b); }
                { int st = UserMode_RunFragment(userhello_pef, (uint32_t)(userhello_pef_end - userhello_pef), 18); char b[64]; snprintf(b, sizeof b, "USER: test 18 (fork writes) -> mask %d of 255\n", st); serial_puts(b); }
                { int st = UserMode_RunFragment(userhello_pef, (uint32_t)(userhello_pef_end - userhello_pef), 19); char b[72]; snprintf(b, sizeof b, "USER: test 19 (resources) -> mask %d of 1023\n", st); serial_puts(b); }
                { int st = UserMode_RunFragment(userhello_pef, (uint32_t)(userhello_pef_end - userhello_pef), 12); char b[64]; snprintf(b, sizeof b, "USER: test 12 (file writes) -> mask %d of 255\n", st); serial_puts(b); }
                /* Three processes at once - two busy-waiting spinners the timer must take the CPU from - while the desktop comes up. */
                extern uint32_t UserMode_Spawn(const void*, uint32_t, long, const char*);
                UserMode_Spawn(userhello_pef, (uint32_t)(userhello_pef_end - userhello_pef), 100, "spin-A");
                UserMode_Spawn(userhello_pef, (uint32_t)(userhello_pef_end - userhello_pef), 101, "spin-B");
                UserMode_Spawn(userhello_pef, (uint32_t)(userhello_pef_end - userhello_pef), 102, "spin-C");
#ifdef LZ_USER_SHELL_DEMO   /* the supervision demo has a window of its own, which the real ring-3 Finder must not share the screen with */
                { extern uint32_t ProcessMgr_StartShell(const void*, uint32_t, long, const char*);
                  ProcessMgr_StartShell(userhello_pef, (uint32_t)(userhello_pef_end - userhello_pef), 10, "test-shell"); }   /* a supervised ring-3 shell: dies twice, then shows its window */
#endif
            }
        }

        /* Initial file system contents are now created during volume creation in HFS_CreateBlankVolume() */
        serial_puts("  Initial file system contents created during volume initialization\n");
    } else {
        serial_puts("  WARNING: Failed to mount boot volume\n");
    }

    /* ATA volumes will be mounted after Finder initializes */

    /* TextEdit */
    TEInit();
    serial_puts("  TextEdit initialized\n"); { extern void BootScreen_Progress(int); BootScreen_Progress(86); }

    /* Dialog Manager */
    InitDialogs(NULL);
    serial_puts("  Dialog Manager initialized\n");

    /* Cursor */
    InitCursor();
    serial_puts("  Cursor initialized\n");

    /* Control Manager */
    InitControlManager_Sys7();
    serial_puts("  Control Manager initialized\n"); { extern void BootScreen_Progress(int); BootScreen_Progress(90); }

#ifdef CTRL_SMOKE_TEST
    /* Create control smoke test window */
    extern void InitControlSmokeTest(void);
    InitControlSmokeTest();
#endif

    /* List Manager */
    InitListManager();
    serial_puts("  List Manager initialized\n");

    /* Event Manager */
    InitEvents(20);  /* Initialize with 20 event queue entries */
    serial_puts("  Event Manager initialized\n"); { extern void BootScreen_Progress(int); BootScreen_Progress(94); }

    /* Event Dispatcher */
    extern void InitEventDispatcher(void);
    InitEventDispatcher();
    serial_puts("  Event Dispatcher initialized\n");

    /* Application Switcher */
    extern OSErr AppSwitcher_Init(void);
    AppSwitcher_Init();
    serial_puts("  Application Switcher initialized\n");

    /* Process Manager - for application launching */
    extern OSErr ProcessManager_Initialize(void);
    if (ProcessManager_Initialize() == noErr) {
        serial_puts("  Process Manager initialized\n"); { extern void BootScreen_Progress(int); BootScreen_Progress(98); }
    } else {
        serial_puts("  WARNING: Process Manager initialization failed\n");
    }

    /*
     * Load a CODE resource and run it. This is the path the whole 68K
     * interpreter exists for, and it used to be behind a build flag nobody
     * set - so nothing knew whether it worked. It reports only when it fails.
     */
    {
        extern void SegmentLoader_TestBoot(void);
        SegmentLoader_TestBoot();
    }

#ifdef INTEGRATION_TESTS
    /* Phase 1 Integration Test Suite */
    extern OSErr IntegrationTests_Initialize(void);
    extern void IntegrationTests_Run(void);
    extern void IntegrationTests_Cleanup(void);
    serial_puts("\n");
    if (IntegrationTests_Initialize() == noErr) {
        IntegrationTests_Run();
        IntegrationTests_Cleanup();
    }
    serial_puts("\n");
#endif

#ifdef PHASE2_TESTS
    /* Phase 2 Integration Test Suites */
    extern OSErr Phase2_EventDispatch_Initialize(void);
    extern void Phase2_EventDispatch_Run(void);
    extern void Phase2_EventDispatch_Cleanup(void);
    extern OSErr Phase2_FileIO_Initialize(void);
    extern void Phase2_FileIO_Run(void);
    extern void Phase2_FileIO_Cleanup(void);
    extern OSErr Phase2_DialogManager_Initialize(void);
    extern void Phase2_DialogManager_Run(void);
    extern void Phase2_DialogManager_Cleanup(void);
    extern OSErr Phase2_TextEdit_Initialize(void);
    extern void Phase2_TextEdit_Run(void);
    extern void Phase2_TextEdit_Cleanup(void);
    extern OSErr Phase2_QuickDraw_Initialize(void);
    extern void Phase2_QuickDraw_Run(void);
    extern void Phase2_QuickDraw_Cleanup(void);
    extern OSErr Phase2_WindowManager_Initialize(void);
    extern void Phase2_WindowManager_Run(void);
    extern void Phase2_WindowManager_Cleanup(void);
    extern OSErr Phase2_AppStartup_Initialize(void);
    extern void Phase2_AppStartup_Run(void);
    extern void Phase2_AppStartup_Cleanup(void);
    extern OSErr Phase2_SoundManager_Initialize(void);
    extern void Phase2_SoundManager_Run(void);
    extern void Phase2_SoundManager_Cleanup(void);
    extern OSErr Phase2_Rendering_Initialize(void);
    extern void Phase2_Rendering_Run(void);
    extern void Phase2_Rendering_Cleanup(void);

    serial_puts("\n");

    /* EventDispatch Tests */
    if (Phase2_EventDispatch_Initialize() == noErr) {
        Phase2_EventDispatch_Run();
        Phase2_EventDispatch_Cleanup();
    }

    /* FileIO Tests */
    if (Phase2_FileIO_Initialize() == noErr) {
        Phase2_FileIO_Run();
        Phase2_FileIO_Cleanup();
    }

    /* DialogManager Tests */
    if (Phase2_DialogManager_Initialize() == noErr) {
        Phase2_DialogManager_Run();
        Phase2_DialogManager_Cleanup();
    }

    /* TextEdit Tests */
    if (Phase2_TextEdit_Initialize() == noErr) {
        Phase2_TextEdit_Run();
        Phase2_TextEdit_Cleanup();
    }

    /* QuickDraw Tests */
    if (Phase2_QuickDraw_Initialize() == noErr) {
        Phase2_QuickDraw_Run();
        Phase2_QuickDraw_Cleanup();
    }

    /* WindowManager Tests */
    if (Phase2_WindowManager_Initialize() == noErr) {
        Phase2_WindowManager_Run();
        Phase2_WindowManager_Cleanup();
    }

    /* AppStartup Tests */
    if (Phase2_AppStartup_Initialize() == noErr) {
        Phase2_AppStartup_Run();
        Phase2_AppStartup_Cleanup();
    }

    /* SoundManager Tests */
    if (Phase2_SoundManager_Initialize() == noErr) {
        Phase2_SoundManager_Run();
        Phase2_SoundManager_Cleanup();
    }

    /* Rendering Tests */
    if (Phase2_Rendering_Initialize() == noErr) {
        Phase2_Rendering_Run();
        Phase2_Rendering_Cleanup();
    }

    serial_puts("\n");
#endif

    /* Initialize PS/2 input devices before Modern Input */
    if (InitPS2Controller()) {
        serial_puts("  PS/2 controller initialized\n");
    } else {
        serial_puts("  WARNING: PS/2 controller initialization failed\n");
    }

    /* Initialize Modern Input System for PS/2 devices */
    extern SInt16 InitModernInput(const char* platform);
    if (InitModernInput("PS2") == noErr) {
        serial_puts("  Modern Input System initialized for PS/2\n");
    } else {
        serial_puts("  WARNING: Modern Input System initialization failed\n");
    }

    /* Initialize Sound Manager */
    extern OSErr SoundManagerInit(void);
    if (SoundManagerInit() == noErr) {
        serial_puts("  Sound Manager initialized\n");
    } else {
        serial_puts("  WARNING: Sound Manager initialization failed\n");
    }

    /* Initialize Speech Manager */
    extern OSErr SpeechManagerInit(void);
    if (SpeechManagerInit() == noErr) {
        serial_puts("  Speech Manager initialized\n");
    } else {
        serial_puts("  WARNING: Speech Manager initialization failed\n");
    }


    /* Initialize Finder */
    serial_puts("  Initializing Finder...\n");
    OSErr err = InitializeFinder();
    if (err == noErr) {
        serial_puts("  Finder initialized\n");
        {   /* the Trash rule: an item in the Trash (at any depth) is "inside"; one elsewhere is not */
            extern bool Trash_GetDir(VRefNum, DirID*); extern bool Trash_IsInside(VRefNum, FileID);
            VRefNum bv = VFS_GetBootVRef(); DirID td = 0, sub = 0; FileID inT = 0, deep = 0, outT = 0; int ok = 0;
            if (Trash_GetDir(bv, &td)) {
                if (VFS_CreateFile(bv, td, "TrashRuleTest", 0x54455854, 0x74747874, &inT) && Trash_IsInside(bv, inT)) ok |= 1;
                if (VFS_CreateFolder(bv, td, "TrashRuleDir", &sub) && VFS_CreateFile(bv, sub, "Deep", 0x54455854, 0x74747874, &deep) && Trash_IsInside(bv, deep)) ok |= 2;
                if (VFS_CreateFile(bv, 2, "TrashRuleOut", 0x54455854, 0x74747874, &outT) && !Trash_IsInside(bv, outT)) ok |= 4;
                if (inT) VFS_Delete(bv, inT); if (deep) VFS_Delete(bv, deep); if (sub) VFS_Delete(bv, sub); if (outT) VFS_Delete(bv, outT);
            }
            char b[64]; snprintf(b, sizeof b, "TRASH: rule test mask %d of 7\n", ok); serial_puts(b);
            { extern bool DT_FindApplication(uint32_t, int16_t*, uint32_t*); int m = 0;
              if (DT_FindApplication('ttxt', 0, 0)) m |= 1; if (!DT_FindApplication('zzzz', 0, 0)) m |= 2;
              snprintf(b, sizeof b, "DesktopDB: creator lookup mask %d of 3\n", m); serial_puts(b); }
        }

        /* Now mount ATA volumes (callback is registered) */
        extern int hal_storage_get_drive_count(void);
        extern bool VFS_MountATA(int ata_device_index, const char* volName, VRefNum* vref);
        extern bool VFS_FormatATA(int ata_device_index, const char* volName);

        int ata_count = hal_storage_get_drive_count();
        if (ata_count > 0) {
            serial_puts("  Mounting detected ATA volumes...\n");
            for (int i = 0; i < ata_count; i++) {
                VRefNum vref = 0;
                char volName[32];
                volName[0] = 'A'; volName[1] = 'T'; volName[2] = 'A'; volName[3] = ' ';
                volName[4] = 'D'; volName[5] = 'i'; volName[6] = 's'; volName[7] = 'k';
                volName[8] = ' '; volName[9] = '0' + i; volName[10] = '\0';

                /* Try to mount - will fail if disk is not formatted */
                if (VFS_MountATA(i, volName, &vref)) {
                    serial_puts("  ATA volume mounted and added to desktop\n");
                } else {
                    serial_puts("  WARNING: ATA disk is not formatted with HFS\n");
                    serial_puts("  Use VFS_FormatATA() to format this disk\n");
                }
            }
        }
    } else {
        serial_puts("  Finder initialization failed\n");
        serial_puts("  Activating fallback desktop menus\n");
        create_system71_windows();
    }

}

#if 1  /* Performance tests always available */
/* Performance measurement helpers */
static inline uint64_t rdtsc_now(void) {
    return 0;  /* Not supported on this platform */
}

/* Resource Manager performance benchmark */
static void bench_getresource(void) {
    const int N = 100;
    uint64_t cold_start, cold_end, warm_start, warm_end;
    uint64_t tsc_hz = 2000000000ULL;  /* Default 2GHz if not available */

    /* Try to get actual frequency from TimeBase */
    /* For now, use default 2GHz - would need to expose TimeBase info properly */
    /* This would need to be exposed from TimeBase.c in a real implementation */

    /* Cold misses - first access */
    cold_start = rdtsc_now();
    for (int i = 0; i < N; i++) {
        Handle h = GetResource('PAT ', 1 + (i % 10));
        if (h) ReleaseResource(h);
    }
    cold_end = rdtsc_now();

    /* Warm hits - cached access */
    warm_start = rdtsc_now();
    for (int i = 0; i < N; i++) {
        Handle h = GetResource('PAT ', 1 + (i % 10));
        if (h) ReleaseResource(h);
    }
    warm_end = rdtsc_now();

    /* Convert cycles to microseconds */
    uint64_t cold_cycles = cold_end - cold_start;
    uint64_t warm_cycles = warm_end - warm_start;
    uint64_t cold_us = udiv64(cold_cycles * 1000000ULL, tsc_hz);
    uint64_t warm_us = udiv64(warm_cycles * 1000000ULL, tsc_hz);
    uint64_t cold_per = udiv64(cold_us, N);
    uint64_t warm_per = udiv64(warm_us, N);

    serial_puts("[RM PERF] ");
    print_hex((uint32_t)cold_per);
    serial_puts(" us/cold, ");
    print_hex((uint32_t)warm_per);
    serial_puts(" us/warm\n");
}

/* Time Manager stale callback test */
static volatile int tm_test_called = 0;
static void tm_test_cb(TMTask *t) {
    (void)t;
    tm_test_called++;
}

static void test_cancel_stale(void) {
    TMTask t = {0};

    /* Insert and prime task */
    InsTime(&t);
    t.tmAddr = (void*)tm_test_cb;
    PrimeTime(&t, 1000);  /* 1ms */

    /* Simulate ISR enqueue by calling TimerISR */
    TimeManager_TimerISR();

    /* Cancel the task */
    CancelTime(&t);

    /* Drain deferred queue */
    TimeManager_DrainDeferred(16, 2000);

    /* Check if callback fired */
    if (tm_test_called != 0) {
        serial_puts("[TM TEST] stale callback FIRED (BUG)\n");
    } else {
        serial_puts("[TM TEST] stale callback suppressed (OK)\n");
    }

    /* Clean up */
    RmvTime(&t);
    tm_test_called = 0;
}

/* Run all performance tests */
static void run_performance_tests(void) {
    serial_puts("\n=== Running Performance Tests ===\n");

#ifdef ENABLE_RESOURCES
    bench_getresource();
#endif

    test_cancel_stale();

    serial_puts("=== Performance Tests Complete ===\n\n");
}
#endif /* Performance tests */

/* Create System 7.1 windows using real Window Manager */
static void create_system71_windows(void) {
    MenuHandle appleMenu, fileMenu, editMenu;

    /* Create Apple menu */
    static unsigned char appleTitle[] = {1, 0x14};  /* Pascal string: length 1, Apple symbol */
    appleMenu = NewMenu(128, appleTitle);
    if (appleMenu) {
        static Str255 aboutItem;
        c2pstrcpy(aboutItem, "About System 7.1..."); /* Pascal string */
        AppendMenu(appleMenu, aboutItem);
        InsertMenu(appleMenu, 0);
    }

    /* Create File menu */
    static Str255 fileTitle;
    c2pstrcpy(fileTitle, "File");  /* Pascal string: "File" */
    fileMenu = NewMenu(129, fileTitle);
    if (fileMenu) {
        static Str255 fileItems;
        c2pstrcpy(fileItems, "New/N;Open.../O;-;Close/W;Save/S;Save As...;-;Quit/Q"); /* Pascal string */
        AppendMenu(fileMenu, fileItems);
        InsertMenu(fileMenu, 0);
    }

    /* Create Edit menu */
    static Str255 editTitle;
    c2pstrcpy(editTitle, "Edit");  /* Pascal string: "Edit" */
    editMenu = NewMenu(130, editTitle);
    if (editMenu) {
        static Str255 editItems;
        c2pstrcpy(editItems, "Undo/Z;-;Cut/X;Copy/C;Paste/V;Clear"); /* Pascal string */
        AppendMenu(editMenu, editItems);
        InsertMenu(editMenu, 0);
    }

    /* Draw the menu bar */
    serial_puts("MAIN: About to call DrawMenuBar\n");
    DrawMenuBar();
    serial_puts("MAIN: DrawMenuBar returned\n");

    /* Test windows removed - let Finder/applications create their own windows */
}

/* Mouse state from PS2 controller */
extern struct {
    int16_t x;
    int16_t y;
    uint8_t buttons;
    uint8_t packet[3];
    uint8_t packet_index;
} g_mouseState;

/* Cursor state variables for direct framebuffer cursor drawing */
static int16_t cursor_old_x = -1;
static int16_t cursor_old_y = -1;
static uint32_t cursor_saved_pixels[16][16];  /* Save area under cursor */
static bool cursor_saved = false;

/* InvalidateCursor - Force cursor redraw by resetting cursor state */
void InvalidateCursor(void) {
    cursor_saved = false;
    cursor_old_x = -1;
    cursor_old_y = -1;
}

/* CursorLift / CursorDrop - take the pointer off the screen before something draws under it, and put it back after.
 * HideCursor alone only lowers the visibility level; the image is erased by the next UpdateCursorDisplay, so a caller that
 * draws first leaves the saved background stale and the part of the arrow outside the redrawn area stays behind. */
extern void HideCursor(void);
extern void ShowCursor(void);
void UpdateCursorDisplay(void);
void CursorLift(void) { HideCursor(); UpdateCursorDisplay(); }
void CursorDrop(void) { ShowCursor(); }

/* ---- the pointer as an overlay ----------------------------------------------------------------------------
 * When the desktop is a RAM surface shown by DM_PresentMain, the pointer is never drawn into the surface at all: it is
 * composited onto the display copy each time the surface is presented. Nothing is saved or restored under it, so nothing
 * can be left behind when the screen under the pointer changes (windows, menus, dialogs all just draw), and menu
 * tracking and modal loops need no cursor bookkeeping. The save-under path below is only the fallback for a machine
 * showing the firmware framebuffer directly. */
extern int DM_SurfaceInUse(void);
static struct { int visible; int x, y; const Cursor* img; const uint32_t* color; } g_ptr;

void Pointer_Composite(uint32_t* dst, uint32_t pitchDwords, uint32_t w, uint32_t h) {
    if (!g_ptr.visible || !g_ptr.img) return;
    for (int row = 0; row < 16; row++) {
        int py = g_ptr.y + row;
        if (py < 0 || py >= (int)h) continue;
        uint16_t bits = g_ptr.img->data[row], mask = g_ptr.img->mask[row];
        for (int col = 0; col < 16; col++) {
            int px = g_ptr.x + col;
            if (px < 0 || px >= (int)w || !(mask & (0x8000 >> col))) continue;
            dst[(uint32_t)py * pitchDwords + (uint32_t)px] = g_ptr.color ? (g_ptr.color[row * 16 + col] | 0xFF000000u)
                                                            : ((bits & (0x8000 >> col)) ? 0xFF000000u : 0xFFFFFFFFu);
        }
    }
}

static void update_pointer_overlay(void) {
    extern int IsCursorVisible(void);
    extern const Cursor* CursorManager_GetCurrentCursorImage(void);
    extern const uint32_t* CursorManager_GetCurrentColorImage(void);
    extern Point CursorManager_GetCursorHotspot(void);
    extern void CursorManager_HandleMouseMotion(Point newPos);
    const Cursor* img = CursorManager_GetCurrentCursorImage();
    if (!img) return;
    Point m; GetMouse(&m);
    CursorManager_HandleMouseMotion(m);
    Point hs = CursorManager_GetCursorHotspot();
    int vis = IsCursorVisible();
    int x = m.h - hs.h, y = m.v - hs.v;
    const uint32_t* col = CursorManager_GetCurrentColorImage();
    if (vis == g_ptr.visible && x == g_ptr.x && y == g_ptr.y && img == g_ptr.img && col == g_ptr.color) return;
    g_ptr.visible = vis; g_ptr.x = x; g_ptr.y = y; g_ptr.img = img; g_ptr.color = col;
    extern void DM_PresentMain(void); DM_PresentMain();
}

/* UpdateCursorDisplay - Update cursor on screen if mouse has moved */
void UpdateCursorDisplay(void) {
    if (DM_SurfaceInUse()) { update_pointer_overlay(); return; }
    extern void* framebuffer;
    extern uint32_t desk_width, desk_height, fb_pitch;
    extern int IsCursorVisible(void);
    extern const Cursor* CursorManager_GetCurrentCursorImage(void);
    extern Point CursorManager_GetCursorHotspot(void);
    extern void CursorManager_HandleMouseMotion(Point newPos);
    extern Boolean IsMenuTrackingNew(void);

    /* Don't update cursor display while menu is being tracked - prevents cursor changes during menu operations */
    if (IsMenuTrackingNew()) {
        return;
    }

    const Cursor* cursorImage = CursorManager_GetCurrentCursorImage();
    if (!cursorImage) {
        return;
    }

    /* Use GetMouse for platform-independent mouse position */
    Point mousePoint;
    GetMouse(&mousePoint);
    CursorManager_HandleMouseMotion(mousePoint);

    /* Check if cursor is hidden */
    if (!IsCursorVisible()) {
        /* If cursor was previously visible, erase it */
        if (cursor_saved) {
            uint32_t* fb = (uint32_t*)framebuffer;
            int pitch_dwords = fb_pitch / 4;

            for (int row = 0; row < 16; row++) {
                int py = cursor_old_y + row;
                if (py >= 0 && py < desk_height) {
                    for (int col = 0; col < 16; col++) {
                        int px = cursor_old_x + col;
                        if (px >= 0 && px < desk_width) {
                            fb[py * pitch_dwords + px] = cursor_saved_pixels[row][col];
                        }
                    }
                }
            }
            cursor_saved = false;
            { extern void DM_PresentMain(void); DM_PresentMain(); }
        }
        return;  /* Don't draw cursor */
    }

    static Point lastMouse = {SHRT_MIN, SHRT_MIN};

    if (cursor_saved &&
        mousePoint.h == lastMouse.h &&
        mousePoint.v == lastMouse.v) {
        return;
    }

    /* Only redraw if mouse moved or cursor was invalidated */
    /* Simple direct cursor drawing */
    uint32_t* fb = (uint32_t*)framebuffer;
    int pitch_dwords = fb_pitch / 4;

    /* Erase old cursor */
    if (cursor_saved) {
        for (int row = 0; row < 16; row++) {
            int py = cursor_old_y + row;
            if (py >= 0 && py < desk_height) {
                for (int col = 0; col < 16; col++) {
                    int px = cursor_old_x + col;
                    if (px >= 0 && px < desk_width) {
                        fb[py * pitch_dwords + px] = cursor_saved_pixels[row][col];
                    }
                }
            }
        }
    }

    /* Save and draw new cursor */
    extern const uint32_t* CursorManager_GetCurrentColorImage(void);
    const uint32_t* colorImage = CursorManager_GetCurrentColorImage();   /* NULL: use the 1-bit cursor */
    Point hotSpot = CursorManager_GetCursorHotspot();
    int drawX = mousePoint.h - hotSpot.h;
    int drawY = mousePoint.v - hotSpot.v;

    for (int row = 0; row < 16; row++) {
        uint16_t cursor_row = cursorImage->data[row];
        uint16_t mask_row = cursorImage->mask[row];

        int py = drawY + row;
        if (py >= 0 && py < desk_height) {
            for (int col = 0; col < 16; col++) {
                int px = drawX + col;
                if (px >= 0 && px < desk_width) {
                    int idx = py * pitch_dwords + px;

                    /* Save pixel */
                    cursor_saved_pixels[row][col] = fb[idx];

                    /* Draw cursor */
                    if (mask_row & (0x8000 >> col)) {
                        if (colorImage) {
                            fb[idx] = colorImage[row * 16 + col];
                        } else if (cursor_row & (0x8000 >> col)) {
                            fb[idx] = 0xFF000000;  /* Black */
                        } else {
                            fb[idx] = 0xFFFFFFFF;  /* White */
                        }
                    }
                }
            }
        }
    }

    cursor_old_x = drawX;
    cursor_old_y = drawY;
    cursor_saved = true;

    lastMouse = mousePoint;
    { extern void DM_PresentMain(void); DM_PresentMain(); }        /* with the desktop surface in use, put it on the display */
}

/* Kernel main entry point */
void kernel_main(uint32_t magic, uint32_t* mb2_info) {
    /* Initialize serial port for debugging */
    serial_init();
    serial_puts("System 7.1 Portable - Serial Console Initialized\n");

    serial_puts("KERNEL: After serial init\n");

    /* Clear screen and show startup message */
    console_clear();
    serial_puts("KERNEL: After console_clear\n");

#if defined(__x86_64__)
    /* Parse Multiboot2 information */
    parse_multiboot2(magic, mb2_info);
#if defined(__x86_64__)
    { extern void DM_SurfaceSetup(void); DM_SurfaceSetup(); }      /* a virtio-gpu, when there is one, is the display: QuickDraw draws into a RAM surface it shows */
    { extern void rom_client_sync_display(void); rom_client_sync_display(); }
    { extern void BootScreen_Show(void); BootScreen_Show(); }   /* stage 2 of the startup screen, as early as there is a framebuffer */
#endif
#else
    (void)magic;
    (void)mb2_info;
    serial_puts("KERNEL: Getting memory size\n");
    uint32_t mem_bytes = hal_get_memory_size();
    serial_puts("KERNEL: Got memory size\n");
    if (mem_bytes != 0) {
        g_total_memory_kb = mem_bytes / 1024;
        serial_puts("KERNEL: Memory detected\n");
    }
#endif

    serial_puts("KERNEL: Checking framebuffer\n");
    if (!framebuffer) {
        serial_puts("KERNEL: No framebuffer, getting from HAL\n");
        hal_framebuffer_info_t fb_info;
        serial_puts("KERNEL: Calling hal_get_framebuffer_info\n");
        int fb_result = hal_get_framebuffer_info(&fb_info);
        serial_puts("KERNEL: hal_get_framebuffer_info returned\n");
        if (fb_result == 0) {
            serial_puts("KERNEL: Got framebuffer from HAL\n");
            framebuffer = fb_info.framebuffer;
            desk_width = fb_info.width;
            desk_height = fb_info.height;
            fb_pitch = fb_info.pitch;
            fb_bpp = (uint8_t)fb_info.depth;
            fb_red_pos = fb_info.red_offset;
            fb_red_size = fb_info.red_size;
            fb_green_pos = fb_info.green_offset;
            fb_green_size = fb_info.green_size;
            fb_blue_pos = fb_info.blue_offset;
            fb_blue_size = fb_info.blue_size;
        }
    }

    /* Framebuffer will be used by Finder if available */
    if (framebuffer) {
        SYSTEM_LOG_DEBUG("Framebuffer available for Finder desktop\n");
    } else {
        console_puts("No framebuffer available, continuing in text mode\n");
        serial_puts("No framebuffer available, continuing in text mode\n");
    }



    /* Initialize System 7.1 */
    serial_puts("KERNEL: About to call init_system71\n");
    init_system71();
    serial_puts("KERNEL: init_system71 returned\n");

    platform_network_init();

    /* Remove early test - let DrawDesktop do all the drawing */
    if (framebuffer) {
        /* Create and open the desktop port */
        static GrafPort desktopPort;
        OpenPort(&desktopPort);

        /* Apply desktop background pattern to the port so EraseRgn draws gray, not white */
        {
            extern void PM_GetBackPat(Pattern *pat);
            extern void BackPat(const Pattern *pat);
            Pattern deskPat;
            PM_GetBackPat(&deskPat);
            BackPat(&deskPat);
        }

        DrawDesktop();
        hal_framebuffer_present();
    }

    /* Create windows and menus using real System 7.1 APIs */
#ifdef ENABLE_GESTALT
    /* Gestalt smoke test */
    {
        long value;
        OSErr err;

        serial_puts("\n=== Gestalt Smoke Test ===\n");

        /* Test system version */
        err = Gestalt(FOURCC('s','y','s','v'), &value);
        if (err == noErr) {
            serial_puts("[Gestalt] sysv = 0x");
            print_hex(value);
            serial_puts(" (System 7.1)\n");
        } else {
            serial_puts("[Gestalt] sysv query failed\n");
        }

        /* Test Time Manager version */
        err = Gestalt(FOURCC('q','t','i','m'), &value);
        if (err == noErr) {
            serial_puts("[Gestalt] qtim = 0x");
            print_hex(value);
            if (value > 0) {
                serial_puts(" (Time Manager present)\n");
            } else {
                serial_puts(" (Time Manager not initialized)\n");
            }
        }

        /* Test Resource Manager */
        if (Gestalt_Has(FOURCC('r','s','r','c'))) {
            Gestalt(FOURCC('r','s','r','c'), &value);
            serial_puts("[Gestalt] rsrc = 0x");
            print_hex(value);
            serial_puts(" (Resource Manager present)\n");
        }

        /* Test machine type */
        err = Gestalt(FOURCC('m','a','c','h'), &value);
        if (err == noErr) {
            serial_puts("[Gestalt] mach = 0x");
            print_hex(value);
            serial_puts(" (x86 machine)\n");
        }

        /* Test processor type */
        err = Gestalt(FOURCC('p','r','o','c'), &value);
        if (err == noErr) {
            serial_puts("[Gestalt] proc = 0x");
            print_hex(value);
            serial_puts(" (x86 processor)\n");
        }

        /* Test FPU */
        err = Gestalt(FOURCC('f','p','u',' '), &value);
        if (err == noErr) {
            serial_puts("[Gestalt] fpu  = ");
            print_hex(value);
            serial_puts(value ? " (FPU present)\n" : " (No FPU)\n");
        }

        /* Test init bits */
        err = Gestalt(FOURCC('i','n','i','t'), &value);
        if (err == noErr) {
            serial_puts("[Gestalt] init = 0x");
            print_hex(value);
            serial_puts(" (subsystem init bits)\n");
        }

        /* Test unknown selector */
        err = Gestalt(FOURCC('t','e','s','t'), &value);
        if (err == gestaltUnknownErr) {
            serial_puts("[Gestalt] 'test' correctly returned gestaltUnknownErr\n");
        }

        /* Test SysEnv */
        SysEnvRec env;
        err = GetSysEnv(1, &env);
        if (err == noErr) {
            serial_puts("[Gestalt] GetSysEnv: machine=");
            print_hex(env.machineType);
            serial_puts(" sysVers=0x");
            print_hex(env.systemVersion);
            serial_puts(" FPU=");
            print_hex(env.hasFPU);
            serial_puts(" MMU=");
            print_hex(env.hasMMU);
            serial_puts("\n");
        }

        serial_puts("=== Gestalt Test Complete ===\n\n");
    }
#endif

    /* Always run performance tests after initialization for debugging */
    #if 1  /* Enable performance tests */
    run_performance_tests();
    #endif

    /* Main event loop using real Event Manager (console_puts would corrupt framebuffer) */
    EventRecord event __attribute__((unused));

    /* Initial desktop draw now handled by Finder/Desktop Manager */
    serial_puts("MAIN: Desktop init complete\n");

    /* Draw the volume and trash icons */
    extern void DrawVolumeIcon(void);
    serial_puts("MAIN: About to call DrawVolumeIcon\n");
    DrawVolumeIcon();
    serial_puts("MAIN: DrawVolumeIcon returned\n");

    /* Run alert dialog smoke tests */
    #ifdef ALERT_SMOKE_TEST
    extern void InitAlertSmokeTest(void);
    InitAlertSmokeTest();
    #endif

    /* Run List Manager smoke tests */
    #ifdef LIST_SMOKE_TEST
    extern void RunListSmokeTest(void);
    serial_puts("MAIN: Running List Manager smoke tests\n");
    RunListSmokeTest();
    serial_puts("MAIN: List Manager smoke tests complete\n");
    #endif

    /* Run Speech Manager smoke tests */
    #ifdef SPEECH_SMOKE_TEST
    extern void RunSpeechSmokeTest(void);
    serial_puts("MAIN: Running Speech Manager smoke tests\n");
    RunSpeechSmokeTest();
    serial_puts("MAIN: Speech Manager smoke tests complete\n");
    #endif

    /* Draw initial cursor */
#if 1
    /* Draw initial cursor with safety checks */
    if (framebuffer && desk_width > 0 && desk_height > 0) {
        Point initialMouse;
        GetMouse(&initialMouse);
        int16_t x = initialMouse.h;
        int16_t y = initialMouse.v;

        /* Save pixels under cursor position */
        for (int row = 0; row < 16; row++) {
            for (int col = 0; col < 16; col++) {
                int px = x + col;
                int py = y + row;
                if (px >= 0 && px < desk_width && py >= 0 && py < desk_height) {
                    uint32_t* pixel = (uint32_t*)((uint8_t*)framebuffer + py * fb_pitch + px * 4);
                    cursor_saved_pixels[row][col] = *pixel;
                }
            }
        }

        /* Draw cursor using arrow_cursor and arrow_cursor_mask data */
        for (int row = 0; row < 16; row++) {
            uint16_t cursor_row = (arrow_cursor[row*2] << 8) | arrow_cursor[row*2 + 1];
            uint16_t mask_row = (arrow_cursor_mask[row*2] << 8) | arrow_cursor_mask[row*2 + 1];

            for (int col = 0; col < 16; col++) {
                if (mask_row & (0x8000 >> col)) {  /* Check mask bit */
                    int px = x + col;
                    int py = y + row;
                    if (px >= 0 && px < desk_width && py >= 0 && py < desk_height) {
                        uint32_t* pixel = (uint32_t*)((uint8_t*)framebuffer + py * fb_pitch + px * 4);
                        /* Draw black for cursor bits, white for background */
                        if (cursor_row & (0x8000 >> col)) {
                            *pixel = 0xFF000000;  /* Black */
                        } else {
                            *pixel = 0xFFFFFFFF;  /* White */
                        }
                    }
                }
            }
        }

        cursor_old_x = x;
        cursor_old_y = y;
        cursor_saved = true;
    }
#endif

    Point lastMousePos;
    GetMouse(&lastMousePos);
    int16_t last_mouse_x = lastMousePos.h;
    int16_t last_mouse_y = lastMousePos.v;
    volatile uint32_t debug_counter __attribute__((unused)) = 0;

    /* Add cursor update counter to throttle cursor redraws */
    static uint32_t cursor_update_counter = 0;

    SYSTEM_LOG_DEBUG("MAIN: Entering main event loop NOW!\n");
    serial_puts("MAIN: Entering event loop\n");
    extern void uart_flush(void);
    uart_flush();

#if defined(__x86_64__)
    if (!xhci_hid_available()) {
        serial_puts("KERNEL: Late xHCI reinit (no HID found yet)\n");
        xhci_init_x86();
    } else {
        serial_puts("KERNEL: xHCI HID already present\n");
    }

    if (xhci_has_absolute_pointer()) {
        serial_puts("KERNEL: USB tablet detected — switching mouse source\n");
        hal_input_set_mouse_source(kMouseSourceUSBTablet);
    } else {
        serial_puts("KERNEL: No USB tablet found — using PS/2 mouse\n");
    }

    /* Enable interrupt-driven mode (fixes freeze on real hardware) */
    serial_puts("KERNEL: Enabling hardware interrupts...\n");
    PS2_SetIRQDriven(true);
    __asm__ volatile("sti");  /* Enable interrupts globally */
    serial_puts("KERNEL: Interrupts ENABLED (IRQ-driven mode)\n");
#endif

    { extern void SysError_SystemUp(void); SysError_SystemUp(); }   /* from here a fault shows the System Error dialog */
    {   /* the ring-3 Finder starts when everything the kernel paints at startup is done, so its windows are not painted over */
        extern uint32_t UserMode_Spawn(const void*, uint32_t, long, const char*);
        extern const char userhello_pef[], userhello_pef_end[];
        UserMode_Spawn(userhello_pef, (uint32_t)(userhello_pef_end - userhello_pef), 14, "finder");
    }
    while (1) {
#ifdef CTRL_SMOKE_TEST
        { extern void ControlGallery_Tick(void); ControlGallery_Tick(); }   /* the control gallery (ControlSmoke.c) */
#endif
        { extern void ControlStrip_Tick(void); ControlStrip_Tick(); extern void AppList_Tick(void); AppList_Tick(); extern void AppPalette_Tick(void); AppPalette_Tick(); extern void DM_Tick(void); DM_Tick(); }   /* module tickles; keeps the strip drawn on top */
        { extern void ProcessMgr_Supervise(void); ProcessMgr_Supervise(); extern void UserToolbox_SyncMenuBar(void); UserToolbox_SyncMenuBar(); }   /* keep the ring-3 shell running */
        /* Timer ISR is now called via hardware interrupt (IRQ0), not manual polling */
        TimeManager_DrainDeferred(16, 1000);  /* Process up to 16 tasks, max 1ms */

        platform_network_poll();

#ifdef ENABLE_PROCESS_COOP
        /* Cooperative yield point - let other processes run */
        static EventRecord evt;
        if (GetNextEvent(everyEvent, &evt)) {
            /* Got an event - dispatch it */
            SYSTEM_LOG_DEBUG("MAIN: GetNextEvent -> 1, what=%d at (%d,%d)\n",
                         evt.what, evt.where.h, evt.where.v);
            SYSTEM_LOG_DEBUG("MAIN: About to call DispatchEvent(&evt) where evt.what=%d\n", evt.what);
            DispatchEvent(&evt);
            SYSTEM_LOG_DEBUG("MAIN: DispatchEvent returned\n");

            /* Process any pending deferred window creation (About dialog, etc.)
             * This must happen AFTER DispatchEvent completes to avoid event re-entry deadlock */
            extern void AboutWindow_ProcessPendingCreation(void);
            AboutWindow_ProcessPendingCreation();

            MemoryManager_CheckSuspectBlock("after_dispatch(coop)");
        }
        /* Always give the other processes their turn - also after an event. A window that is waiting for its ring-3
         * owner to redraw keeps GetNextEvent reporting an update, and a kernel that only yielded when idle would
         * never let that owner run. */
        Proc_Yield();
#endif /* ENABLE_PROCESS_COOP */

        /* Poll USB HID devices (xHCI) */
        xhci_poll_hid_x86();
        /* Process modern input events (PS/2 keyboard and mouse) */
        extern void ProcessModernInput(void);
        ProcessModernInput();

        /* Throttle ONLY cursor drawing, not event processing */
        cursor_update_counter++;
        if (cursor_update_counter < 2) {
            /* Skip only the cursor drawing, but continue to process events below */
            goto skip_cursor_drawing;
        }
        cursor_update_counter = 0;

        /* Redraw cursor if mouse moved */
#if 1
        Point currentMouse;
        GetMouse(&currentMouse);
        if (currentMouse.h != last_mouse_x || currentMouse.v != last_mouse_y) {
            /* Clamp mouse position to screen bounds */
            int16_t x = currentMouse.h;
            int16_t y = currentMouse.v;

            if (x < 0) x = 0;
            if (x >= desk_width) x = desk_width - 1;
            if (y < 0) y = 0;
            if (y >= desk_height) y = desk_height - 1;

            /* Simple direct cursor drawing */
            uint32_t* fb = (uint32_t*)framebuffer;
            int pitch_dwords = fb_pitch / 4;

            /* Erase old cursor */
            if (cursor_saved) {
                for (int row = 0; row < 16; row++) {
                    int py = cursor_old_y + row;
                    if (py >= 0 && py < desk_height) {
                        for (int col = 0; col < 16; col++) {
                            int px = cursor_old_x + col;
                            if (px >= 0 && px < desk_width) {
                                fb[py * pitch_dwords + px] = cursor_saved_pixels[row][col];
                            }
                        }
                    }
                }
            }

            /* Save and draw new cursor */
            for (int row = 0; row < 16; row++) {
                uint16_t cursor_row = (arrow_cursor[row*2] << 8) | arrow_cursor[row*2 + 1];
                uint16_t mask_row = (arrow_cursor_mask[row*2] << 8) | arrow_cursor_mask[row*2 + 1];

                int py = y + row;
                if (py >= 0 && py < desk_height) {
                    for (int col = 0; col < 16; col++) {
                        int px = x + col;
                        if (px >= 0 && px < desk_width) {
                            int idx = py * pitch_dwords + px;

                            /* Save pixel */
                            cursor_saved_pixels[row][col] = fb[idx];

                            /* Draw cursor */
                            if (mask_row & (0x8000 >> col)) {
                                if (cursor_row & (0x8000 >> col)) {
                                    fb[idx] = 0xFF000000;  /* Black */
                                } else {
                                    fb[idx] = 0xFFFFFFFF;  /* White */
                                }
                            }
                        }
                    }
                }
            }

            cursor_old_x = x;
            cursor_old_y = y;
            cursor_saved = true;

            last_mouse_x = currentMouse.h;
            last_mouse_y = currentMouse.v;

            /* Update menu highlighting if tracking */
            extern Boolean IsMenuTrackingNew(void);
            extern void UpdateMenuTrackingNew(Point mousePt);
            if (IsMenuTrackingNew()) {
                Point currentPos = {y, x};  /* Point is {v, h} in QuickDraw */
                UpdateMenuTrackingNew(currentPos);
            }

            /* Only redraw desktop very rarely - the cursor handles its own drawing */
            static int movement_count = 0;
            movement_count++;
            if (movement_count > 10000) {  /* Redraw desktop every 10000 movements (basically never during normal use) */
                SYSTEM_LOG_DEBUG("MAIN: Full redraw after %d movements\n", movement_count);
                /* TODO: Hook real desktop invalidation once available */
                movement_count = 0;
            }
        }
#endif /* Cursor redraw */

        /* Mouse button tracking moved to EventManager - events are properly dispatched now */

skip_cursor_drawing:
        /* Re-enable SystemTask and GetNextEvent for event processing */
#if 1
        if (framebuffer) {
            hal_framebuffer_present();
        }
        /* System 7.1 cooperative multitasking */
        SystemTask();
        /* Update and render windows */
        extern void WM_Update(void);
        WM_Update();

        /* PS/2 polling is now done inside ProcessModernInput() above.
         * Do NOT call PollPS2Input() here - it would consume events twice! */

        /* Process serial commands for menu testing */
#if DEBUG_SERIAL_MENU_COMMANDS
        process_serial_command();
#endif

        /* Get and process events via DispatchEvent */
#ifndef ENABLE_PROCESS_COOP
        /* Only do this when NOT using ProcessMgr (already handled above) */
        if (GetNextEvent(everyEvent, &event)) {
            /* Log event retrieval */
            SYSTEM_LOG_DEBUG("MAIN: GetNextEvent -> 1, what=%d at (%d,%d)\n",
                         event.what, event.where.h, event.where.v);
            /* Let DispatchEvent handle all events */
            DispatchEvent(&event);
            MemoryManager_CheckSuspectBlock("after_dispatch(main)");
        }
#endif

        /* Process deferred Time Manager tasks
         * IMPORTANT: Call TimerISR each iteration for high-cadence timer checking.
         * This simulates hardware timer interrupts in our freestanding environment.
         */
        TimeManager_DrainDeferred(16, 1000); /* up to 16 callbacks or 1ms of work */
        TimeManager_TimerISR(); /* Poll timer (simulated ISR) - must be called each loop */
#endif /* #if 1 */

        /* Yield CPU hint - PAUSE reduces power in spin-wait loops and signals
         * the hypervisor that we're idle. Unlike HLT, PAUSE doesn't block
         * execution — it just adds a brief delay (~10-100 cycles) and lets
         * QEMU's host CPU breathe. */
#if defined(__x86_64__)
        __asm__ volatile("pause");
#endif
    }
}

/* System Default Icons
 * Provides built-in icons until resources are loaded
 */

#include "Finder/Icon/icon_types.h"
#include "Finder/Icon/icon_system.h"
#include <stdint.h>
#include <stddef.h>
#include "folder32.h"

/* Import existing HD icon data from hd_icon.c */

/* Import authentic trash icons from trash_icons.c */

/* Import color icon data from color_icons.c */

/* Generic folder icon: colour, generated from resources/icons/folder.svg by
 * scripts/gen_folder_icon.sh (32x32 desktop/window, 16x16 list view). */

/* Generic document icon: colour, generated from resources/icons/generic_file.png by
 * scripts/gen_folder_icon.sh. */

/* Old placeholder trash icons - replaced with authentic ones from trash_icons.c */

/* Icon families */
/* Volumes: the LazarusOS hard disk (a drive enclosure with two green activity
 * lights), generated from resources/icons/hard_disk.svg. */
static IconFamily gVolumeIF = {
    .large = {32, 32, kIconColor32, gHardDisk32_ARGB_mask1, gHardDisk32_ARGB_img1, gHardDisk32_ARGB},
    .small = {16, 16, kIconColor32, gHardDisk16_ARGB_mask1, gHardDisk16_ARGB_img1, gHardDisk16_ARGB},
    .hasSmall = true
};

static IconFamily gSystemFolderIF = {
    .large = {32, 32, kIconColor32, gSysFolder32_ARGB_mask1, gSysFolder32_ARGB_img1, gSysFolder32_ARGB},
    .small = {16, 16, kIconColor32, gSysFolder16_ARGB_mask1, gSysFolder16_ARGB_img1, gSysFolder16_ARGB},
    .hasSmall = true
};

static IconFamily gSystemFileIF = {
    .large = {32, 32, kIconColor32, gSysFile32_ARGB_mask1, gSysFile32_ARGB_img1, gSysFile32_ARGB},
    .small = {16, 16, kIconColor32, gSysFile16_ARGB_mask1, gSysFile16_ARGB_img1, gSysFile16_ARGB},
    .hasSmall = true
};

static IconFamily gFinderIF = {
    .large = {32, 32, kIconColor32, gFinder32_ARGB_mask1, gFinder32_ARGB_img1, gFinder32_ARGB},
    .small = {16, 16, kIconColor32, gFinder16_ARGB_mask1, gFinder16_ARGB_img1, gFinder16_ARGB},
    .hasSmall = true
};

static IconFamily gFontSuitcaseIF = {
    .large = {32, 32, kIconColor32, gFontSuitcase32_ARGB_mask1, gFontSuitcase32_ARGB_img1, gFontSuitcase32_ARGB},
    .small = {16, 16, kIconColor32, gFontSuitcase16_ARGB_mask1, gFontSuitcase16_ARGB_img1, gFontSuitcase16_ARGB},
    .hasSmall = true
};

static IconFamily gFontsFolderIF = {
    .large = {32, 32, kIconColor32, gFontsFolder32_ARGB_mask1, gFontsFolder32_ARGB_img1, gFontsFolder32_ARGB},
    .small = {16, 16, kIconColor32, gFontsFolder16_ARGB_mask1, gFontsFolder16_ARGB_img1, gFontsFolder16_ARGB},
    .hasSmall = true
};

static IconFamily gFontFileIF = {
    .large = {32, 32, kIconColor32, gFontFile32_ARGB_mask1, gFontFile32_ARGB_img1, gFontFile32_ARGB},
    .small = {16, 16, kIconColor32, gFontFile16_ARGB_mask1, gFontFile16_ARGB_img1, gFontFile16_ARGB},
    .hasSmall = true
};

static IconFamily gFontLwfnIF = {
    .large = {32, 32, kIconColor32, gFontLwfn32_ARGB_mask1, gFontLwfn32_ARGB_img1, gFontLwfn32_ARGB},
    .small = {16, 16, kIconColor32, gFontLwfn16_ARGB_mask1, gFontLwfn16_ARGB_img1, gFontLwfn16_ARGB},
    .hasSmall = true
};

static IconFamily gAppleMenuFolderIF = {
    .large = {32, 32, kIconColor32, gAppleMenuFolder32_ARGB_mask1, gAppleMenuFolder32_ARGB_img1, gAppleMenuFolder32_ARGB},
    .small = {16, 16, kIconColor32, gAppleMenuFolder16_ARGB_mask1, gAppleMenuFolder16_ARGB_img1, gAppleMenuFolder16_ARGB},
    .hasSmall = true
};

static IconFamily gControlPanelIF = {
    .large = {32, 32, kIconColor32, gControlPanel32_ARGB_mask1, gControlPanel32_ARGB_img1, gControlPanel32_ARGB},
    .small = {16, 16, kIconColor32, gControlPanel16_ARGB_mask1, gControlPanel16_ARGB_img1, gControlPanel16_ARGB},
    .hasSmall = true
};

static IconFamily gExtensionsFolderIF = {
    .large = {32, 32, kIconColor32, gExtensionsFolder32_ARGB_mask1, gExtensionsFolder32_ARGB_img1, gExtensionsFolder32_ARGB},
    .small = {16, 16, kIconColor32, gExtensionsFolder16_ARGB_mask1, gExtensionsFolder16_ARGB_img1, gExtensionsFolder16_ARGB},
    .hasSmall = true
};

static IconFamily gAppearanceIF = {
    .large = {32, 32, kIconColor32, gAppearance32_ARGB_mask1, gAppearance32_ARGB_img1, gAppearance32_ARGB},
    .small = {16, 16, kIconColor32, gAppearance16_ARGB_mask1, gAppearance16_ARGB_img1, gAppearance16_ARGB},
    .hasSmall = true
};

static IconFamily gClippingIF = {
    .large = {32, 32, kIconColor32, gClipping32_ARGB_mask1, gClipping32_ARGB_img1, gClipping32_ARGB},
    .small = {16, 16, kIconColor32, gClipping16_ARGB_mask1, gClipping16_ARGB_img1, gClipping16_ARGB},
    .hasSmall = true
};
static IconFamily gClippingTextIF = {
    .large = {32, 32, kIconColor32, gClippingText32_ARGB_mask1, gClippingText32_ARGB_img1, gClippingText32_ARGB},
    .small = {16, 16, kIconColor32, gClippingText16_ARGB_mask1, gClippingText16_ARGB_img1, gClippingText16_ARGB},
    .hasSmall = true
};
static IconFamily gClippingPictureIF = {
    .large = {32, 32, kIconColor32, gClippingPicture32_ARGB_mask1, gClippingPicture32_ARGB_img1, gClippingPicture32_ARGB},
    .small = {16, 16, kIconColor32, gClippingPicture16_ARGB_mask1, gClippingPicture16_ARGB_img1, gClippingPicture16_ARGB},
    .hasSmall = true
};
static IconFamily gClippingSoundIF = {
    .large = {32, 32, kIconColor32, gClippingSound32_ARGB_mask1, gClippingSound32_ARGB_img1, gClippingSound32_ARGB},
    .small = {16, 16, kIconColor32, gClippingSound16_ARGB_mask1, gClippingSound16_ARGB_img1, gClippingSound16_ARGB},
    .hasSmall = true
};
static IconFamily gApplicationIF = {
    .large = {32, 32, kIconColor32, gApplication32_ARGB_mask1, gApplication32_ARGB_img1, gApplication32_ARGB},
    .small = {16, 16, kIconColor32, gApplication16_ARGB_mask1, gApplication16_ARGB_img1, gApplication16_ARGB},
    .hasSmall = true
};
static IconFamily gDeskAccessoryIF = {
    .large = {32, 32, kIconColor32, gDeskAccessory32_ARGB_mask1, gDeskAccessory32_ARGB_img1, gDeskAccessory32_ARGB},
    .small = {16, 16, kIconColor32, gDeskAccessory16_ARGB_mask1, gDeskAccessory16_ARGB_img1, gDeskAccessory16_ARGB},
    .hasSmall = true
};
static IconFamily gSuitcaseIF = {
    .large = {32, 32, kIconColor32, gSuitcase32_ARGB_mask1, gSuitcase32_ARGB_img1, gSuitcase32_ARGB},
    .small = {16, 16, kIconColor32, gSuitcase16_ARGB_mask1, gSuitcase16_ARGB_img1, gSuitcase16_ARGB},
    .hasSmall = true
};
static IconFamily gDASuitcaseIF = {
    .large = {32, 32, kIconColor32, gDASuitcase32_ARGB_mask1, gDASuitcase32_ARGB_img1, gDASuitcase32_ARGB},
    .small = {16, 16, kIconColor32, gDASuitcase16_ARGB_mask1, gDASuitcase16_ARGB_img1, gDASuitcase16_ARGB},
    .hasSmall = true
};
static IconFamily gHelpFolderIF = {
    .large = {32, 32, kIconColor32, gHelpFolder32_ARGB_mask1, gHelpFolder32_ARGB_img1, gHelpFolder32_ARGB},
    .small = {16, 16, kIconColor32, gHelpFolder16_ARGB_mask1, gHelpFolder16_ARGB_img1, gHelpFolder16_ARGB},
    .hasSmall = true
};
static IconFamily gFolderAppearanceIF = {
    .large = {32, 32, kIconColor32, gFolderAppearance32_ARGB_mask1, gFolderAppearance32_ARGB_img1, gFolderAppearance32_ARGB},
    .small = {16, 16, kIconColor32, gFolderAppearance16_ARGB_mask1, gFolderAppearance16_ARGB_img1, gFolderAppearance16_ARGB},
    .hasSmall = true
};
static IconFamily gFolderAppSupportIF = {
    .large = {32, 32, kIconColor32, gFolderAppSupport32_ARGB_mask1, gFolderAppSupport32_ARGB_img1, gFolderAppSupport32_ARGB},
    .small = {16, 16, kIconColor32, gFolderAppSupport16_ARGB_mask1, gFolderAppSupport16_ARGB_img1, gFolderAppSupport16_ARGB},
    .hasSmall = true
};
static IconFamily gFolderApplicationsIF = {
    .large = {32, 32, kIconColor32, gFolderApplications32_ARGB_mask1, gFolderApplications32_ARGB_img1, gFolderApplications32_ARGB},
    .small = {16, 16, kIconColor32, gFolderApplications16_ARGB_mask1, gFolderApplications16_ARGB_img1, gFolderApplications16_ARGB},
    .hasSmall = true
};
static IconFamily gFolderColorSyncProfilesIF = {
    .large = {32, 32, kIconColor32, gFolderColorSyncProfiles32_ARGB_mask1, gFolderColorSyncProfiles32_ARGB_img1, gFolderColorSyncProfiles32_ARGB},
    .small = {16, 16, kIconColor32, gFolderColorSyncProfiles16_ARGB_mask1, gFolderColorSyncProfiles16_ARGB_img1, gFolderColorSyncProfiles16_ARGB},
    .hasSmall = true
};
static IconFamily gFolderContextualMenuItemsIF = {
    .large = {32, 32, kIconColor32, gFolderContextualMenuItems32_ARGB_mask1, gFolderContextualMenuItems32_ARGB_img1, gFolderContextualMenuItems32_ARGB},
    .small = {16, 16, kIconColor32, gFolderContextualMenuItems16_ARGB_mask1, gFolderContextualMenuItems16_ARGB_img1, gFolderContextualMenuItems16_ARGB},
    .hasSmall = true
};
static IconFamily gFolderControlStripModulesIF = {
    .large = {32, 32, kIconColor32, gFolderControlStripModules32_ARGB_mask1, gFolderControlStripModules32_ARGB_img1, gFolderControlStripModules32_ARGB},
    .small = {16, 16, kIconColor32, gFolderControlStripModules16_ARGB_mask1, gFolderControlStripModules16_ARGB_img1, gFolderControlStripModules16_ARGB},
    .hasSmall = true
};
static IconFamily gFolderDocumentsIF = {
    .large = {32, 32, kIconColor32, gFolderDocuments32_ARGB_mask1, gFolderDocuments32_ARGB_img1, gFolderDocuments32_ARGB},
    .small = {16, 16, kIconColor32, gFolderDocuments16_ARGB_mask1, gFolderDocuments16_ARGB_img1, gFolderDocuments16_ARGB},
    .hasSmall = true
};
static IconFamily gFolderTemplatesIF = {
    .large = {32, 32, kIconColor32, gFolderTemplates32_ARGB_mask1, gFolderTemplates32_ARGB_img1, gFolderTemplates32_ARGB},
    .small = {16, 16, kIconColor32, gFolderTemplates16_ARGB_mask1, gFolderTemplates16_ARGB_img1, gFolderTemplates16_ARGB},
    .hasSmall = true
};
static IconFamily gMonitorsSoundIF = {
    .large = {32, 32, kIconColor32, gMonitorsSound32_ARGB_mask1, gMonitorsSound32_ARGB_img1, gMonitorsSound32_ARGB},
    .small = {16, 16, kIconColor32, gMonitorsSound16_ARGB_mask1, gMonitorsSound16_ARGB_img1, gMonitorsSound16_ARGB},
};
static IconFamily gOpticalIF = {
    .large = {32, 32, kIconColor32, gOptical32_ARGB_mask1, gOptical32_ARGB_img1, gOptical32_ARGB},
    .small = {16, 16, kIconColor32, gOptical16_ARGB_mask1, gOptical16_ARGB_img1, gOptical16_ARGB},
    .hasSmall = true
};
static IconFamily gAlertDirtyStartupIF = {
    .large = {32, 32, kIconColor32, gAlertDirtyStartup32_ARGB_mask1, gAlertDirtyStartup32_ARGB_img1, gAlertDirtyStartup32_ARGB},
    .small = {16, 16, kIconColor32, gAlertDirtyStartup16_ARGB_mask1, gAlertDirtyStartup16_ARGB_img1, gAlertDirtyStartup16_ARGB},
    .hasSmall = true
};
static IconFamily gControlStripModuleIF = {
    .large = {32, 32, kIconColor32, gControlStripModule32_ARGB_mask1, gControlStripModule32_ARGB_img1, gControlStripModule32_ARGB},
    .small = {16, 16, kIconColor32, gControlStripModule16_ARGB_mask1, gControlStripModule16_ARGB_img1, gControlStripModule16_ARGB},
    .hasSmall = true
};
static IconFamily gToolboxRomIF = {
    .large = {32, 32, kIconColor32, gToolboxRom32_ARGB_mask1, gToolboxRom32_ARGB_img1, gToolboxRom32_ARGB},
    .small = {16, 16, kIconColor32, gToolboxRom16_ARGB_mask1, gToolboxRom16_ARGB_img1, gToolboxRom16_ARGB},
    .hasSmall = true
};

static IconFamily gInitIF = {
    .large = {32, 32, kIconColor32, gInit32_ARGB_mask1, gInit32_ARGB_img1, gInit32_ARGB},
    .small = {16, 16, kIconColor32, gInit16_ARGB_mask1, gInit16_ARGB_img1, gInit16_ARGB},
    .hasSmall = true
};

static IconFamily gControlPanelsFolderIF = {
    .large = {32, 32, kIconColor32, gControlPanelsFolder32_ARGB_mask1, gControlPanelsFolder32_ARGB_img1, gControlPanelsFolder32_ARGB},
    .small = {16, 16, kIconColor32, gControlPanelsFolder16_ARGB_mask1, gControlPanelsFolder16_ARGB_img1, gControlPanelsFolder16_ARGB},
    .hasSmall = true
};

static IconFamily gAlertStopIF = {
    .large = {32, 32, kIconColor32, gAlertStop32_ARGB_mask1, gAlertStop32_ARGB_img1, gAlertStop32_ARGB},
    .small = {16, 16, kIconColor32, gAlertStop16_ARGB_mask1, gAlertStop16_ARGB_img1, gAlertStop16_ARGB},
    .hasSmall = true
};

static IconFamily gAlertNoteIF = {
    .large = {32, 32, kIconColor32, gAlertNote32_ARGB_mask1, gAlertNote32_ARGB_img1, gAlertNote32_ARGB},
    .small = {16, 16, kIconColor32, gAlertNote16_ARGB_mask1, gAlertNote16_ARGB_img1, gAlertNote16_ARGB},
    .hasSmall = true
};

static IconFamily gAlertCautionIF = {
    .large = {32, 32, kIconColor32, gAlertCaution32_ARGB_mask1, gAlertCaution32_ARGB_img1, gAlertCaution32_ARGB},
    .small = {16, 16, kIconColor32, gAlertCaution16_ARGB_mask1, gAlertCaution16_ARGB_img1, gAlertCaution16_ARGB},
    .hasSmall = true
};

static IconFamily gFolderIF = {
    .large = {32, 32, kIconColor32, gFolder32_ARGB_mask1, gFolder32_ARGB_img1, gFolder32_ARGB},
    .small = {16, 16, kIconColor32, gFolder16_ARGB_mask1, gFolder16_ARGB_img1, gFolder16_ARGB},
    .hasSmall = true
};

static IconFamily gDocIF = {
    .large = {32, 32, kIconColor32, gDoc32_ARGB_mask1, gDoc32_ARGB_img1, gDoc32_ARGB},
    .small = {16, 16, kIconColor32, gDoc16_ARGB_mask1, gDoc16_ARGB_img1, gDoc16_ARGB},
    .hasSmall = true
};

/* The Trash: a dark can with a light outline; full, its lid leans against the side
 * and papers stick out of the top. From resources/icons/trash_{empty,full}.svg. */
static IconFamily gTrashEmptyIF = {
    .large = {32, 32, kIconColor32, gTrashEmpty32_ARGB_mask1, gTrashEmpty32_ARGB_img1, gTrashEmpty32_ARGB},
    .small = {16, 16, kIconColor32, gTrashEmpty16_ARGB_mask1, gTrashEmpty16_ARGB_img1, gTrashEmpty16_ARGB},
    .hasSmall = true
};

static IconFamily gTrashFullIF = {
    .large = {32, 32, kIconColor32, gTrashFull32_ARGB_mask1, gTrashFull32_ARGB_img1, gTrashFull32_ARGB},
    .small = {16, 16, kIconColor32, gTrashFull16_ARGB_mask1, gTrashFull16_ARGB_img1, gTrashFull16_ARGB},
    .hasSmall = true
};

/* Additional System 7.1 Icons */
/* Battery indicators */

/* Battery empty */
static const uint8_t gBatteryEmptyMask32[128] = {
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0xF8, 0x00, 0xC0, 0x01, 0xF0, 0x00, 0x40, 0x03, 0xE0, 0x00, 0x78, 0x07, 0xC0, 0x00,
    0x08, 0x0F, 0xF0, 0x00, 0x08, 0x03, 0xE0, 0x00, 0x08, 0x07, 0xC0, 0x00, 0xC8, 0x0F, 0x80, 0x00,
    0x08, 0x1F, 0xE0, 0x00, 0x08, 0x03, 0xC0, 0x00, 0x08, 0x07, 0x80, 0x00, 0x08, 0x07, 0x00, 0x00,
    0x08, 0x0E, 0x00, 0x00, 0x08, 0x0C, 0x00, 0x00, 0x08, 0x18, 0x00, 0x00, 0xF8, 0x10, 0x00, 0x00
};

static const uint8_t gBatteryEmptyImg32[128] = {
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0xF8, 0x00, 0xC0, 0x01, 0xF0, 0x00, 0x40, 0x03, 0xE0, 0x00, 0x78, 0x07, 0xC0, 0x00,
    0x08, 0x0F, 0xF0, 0x00, 0x08, 0x03, 0xE0, 0x00, 0x08, 0x07, 0xC0, 0x00, 0xC8, 0x0F, 0x80, 0x00,
    0x08, 0x1F, 0xE0, 0x00, 0x08, 0x03, 0xC0, 0x00, 0x08, 0x07, 0x80, 0x00, 0x08, 0x07, 0x00, 0x00,
    0x08, 0x0E, 0x00, 0x00, 0x08, 0x0C, 0x00, 0x00, 0x08, 0x18, 0x00, 0x00, 0xF8, 0x10, 0x00, 0x00
};

static IconFamily gBatteryEmptyIF = {
    .large = {32, 32, kIconDepth1, gBatteryEmptyMask32, gBatteryEmptyImg32, NULL},
    .hasSmall = false
};

/* Battery 25% */
static const uint8_t gBattery25Mask32[128] = {
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xF8, 0x07, 0x00, 0x00, 0x88, 0x04, 0x00, 0x07, 0x8F, 0xFC,
    0x00, 0x04, 0x00, 0x00, 0x00, 0x04, 0x00, 0x01, 0x00, 0x04, 0x00, 0x01, 0x00, 0x04, 0xF8, 0x07,
    0x00, 0x04, 0x00, 0x01, 0x00, 0x04, 0x00, 0x01, 0x00, 0x04, 0x00, 0x00, 0x00, 0x04, 0x00, 0x00,
    0x00, 0x04, 0x00, 0x00, 0x00, 0x04, 0x00, 0x00, 0x00, 0x04, 0x00, 0x00, 0x00, 0x07, 0xFF, 0xFF
};

static const uint8_t gBattery25Img32[128] = {
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xF8, 0x07, 0x00, 0x00, 0x88, 0x04, 0x00, 0x07, 0x8F, 0xFC,
    0x00, 0x04, 0x00, 0x00, 0x00, 0x04, 0x00, 0x01, 0x00, 0x04, 0x00, 0x01, 0x00, 0x04, 0xF8, 0x07,
    0x00, 0x04, 0x00, 0x01, 0x00, 0x04, 0x00, 0x01, 0x00, 0x04, 0x00, 0x00, 0x00, 0x04, 0x00, 0x00,
    0x00, 0x04, 0x00, 0x00, 0x00, 0x04, 0x00, 0x00, 0x00, 0x04, 0x00, 0x00, 0x00, 0x07, 0xFF, 0xFF
};

static IconFamily gBattery25IF = {
    .large = {32, 32, kIconDepth1, gBattery25Mask32, gBattery25Img32, NULL},
    .hasSmall = false
};

/* Battery 50-75% */
static const uint8_t gBattery50Mask32[128] = {
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x0F, 0x80, 0x00, 0x00, 0x08, 0x80, 0x00, 0x00, 0xF8, 0xF0, 0x00, 0x00,
    0x00, 0x10, 0x00, 0x00, 0x02, 0x10, 0x00, 0x00, 0x02, 0x10, 0x00, 0x00, 0x0F, 0x90, 0x00, 0x00,
    0x02, 0x10, 0x00, 0x00, 0x02, 0x10, 0x00, 0x00, 0x00, 0x10, 0x00, 0x00, 0x00, 0x10, 0x00, 0x00,
    0x00, 0x10, 0x00, 0x00, 0x00, 0x10, 0x00, 0x00, 0x00, 0x10, 0x00, 0x00, 0xFF, 0xF0, 0x00, 0x00
};

static const uint8_t gBattery50Img32[128] = {
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x0F, 0x80, 0x00, 0x00, 0x08, 0x80, 0x00, 0x00, 0xF8, 0xF0, 0x00, 0x00,
    0x00, 0x10, 0x00, 0x00, 0x02, 0x10, 0x00, 0x00, 0x02, 0x10, 0x00, 0x00, 0x0F, 0x90, 0x00, 0x00,
    0x02, 0x10, 0x00, 0x00, 0x02, 0x10, 0x00, 0x00, 0x00, 0x10, 0x00, 0x00, 0x00, 0x10, 0x00, 0x00,
    0x00, 0x10, 0x00, 0x00, 0x00, 0x10, 0x00, 0x00, 0x00, 0x10, 0x00, 0x00, 0xFF, 0xF0, 0x00, 0x00
};

static IconFamily gBattery50IF = {
    .large = {32, 32, kIconDepth1, gBattery50Mask32, gBattery50Img32, NULL},
    .hasSmall = false
};

/* Battery full */
static const uint8_t gBatteryFullMask32[128] = {
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0xF0, 0x00, 0x00, 0x01, 0x10, 0x00, 0x00, 0x0F, 0x1F,
    0x00, 0x00, 0x08, 0x00, 0x00, 0x00, 0x08, 0x00, 0x00, 0x00, 0x08, 0x00, 0x00, 0x00, 0x09, 0xF0,
    0x00, 0x00, 0x08, 0x00, 0x00, 0x00, 0x08, 0x00, 0x00, 0x00, 0x08, 0x00, 0x00, 0x00, 0x08, 0x00,
    0x00, 0x00, 0x08, 0x00, 0x00, 0x00, 0x08, 0x00, 0x00, 0x00, 0x08, 0x00, 0x00, 0x00, 0x0F, 0xFF
};

static const uint8_t gBatteryFullImg32[128] = {
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0xF0, 0x00, 0x00, 0x01, 0x10, 0x00, 0x00, 0x0F, 0x1F,
    0x00, 0x00, 0x08, 0x00, 0x00, 0x00, 0x08, 0x00, 0x00, 0x00, 0x08, 0x00, 0x00, 0x00, 0x09, 0xF0,
    0x00, 0x00, 0x08, 0x00, 0x00, 0x00, 0x08, 0x00, 0x00, 0x00, 0x08, 0x00, 0x00, 0x00, 0x08, 0x00,
    0x00, 0x00, 0x08, 0x00, 0x00, 0x00, 0x08, 0x00, 0x00, 0x00, 0x08, 0x00, 0x00, 0x00, 0x0F, 0xFF
};

static IconFamily gBatteryFullIF = {
    .large = {32, 32, kIconDepth1, gBatteryFullMask32, gBatteryFullImg32, NULL},
    .hasSmall = false
};

/* Hard disk/System volume */


static IconFamily gHardDiskIF = {
    .large = {32, 32, kIconColor32, gHardDisk32_ARGB_mask1, gHardDisk32_ARGB_img1, gHardDisk32_ARGB},
    .small = {16, 16, kIconColor32, gHardDisk16_ARGB_mask1, gHardDisk16_ARGB_img1, gHardDisk16_ARGB},
    .hasSmall = true
};

/* Public API */
const IconFamily* IconSys_DefaultFolder(void) { return &gFolderIF; }
const IconFamily* IconSys_SystemFolder(void)  { return &gSystemFolderIF; }
const IconFamily* IconSys_SystemFile(void)    { return &gSystemFileIF; }
const IconFamily* IconSys_Finder(void)        { return &gFinderIF; }
const IconFamily* IconSys_FontSuitcase(void)  { return &gFontSuitcaseIF; }
const IconFamily* IconSys_FontsFolder(void)   { return &gFontsFolderIF; }
const IconFamily* IconSys_FontFile(void)      { return &gFontFileIF; }
const IconFamily* IconSys_MonitorsSound(void) { return &gMonitorsSoundIF; }
const IconFamily* IconSys_ControlPanel(void)  { return &gControlPanelIF; }
const IconFamily* IconSys_ExtensionsFolder(void) { return &gExtensionsFolderIF; }
const IconFamily* IconSys_HelpFolder(void)       { return &gHelpFolderIF; }
const IconFamily* IconSys_Init(void)          { return &gInitIF; }
const IconFamily* IconSys_Appearance(void)    { return &gAppearanceIF; }
const IconFamily* IconSys_ToolboxRom(void)    { return &gToolboxRomIF; }
const IconFamily* IconSys_ArtByID(int16_t id) {                  /* art of our own for an icon ID of the System tables; the others are in the imported table */
    switch (id < 0 ? -id : id) {
        case 3800: return &gClippingIF;
        case 3801: return &gClippingPictureIF;
        case 3802: return &gClippingTextIF;
        case 3803: return &gClippingSoundIF;
        case 3701: return &gDASuitcaseIF;                           /* a desk accessory suitcase, type 'DFIL' */
        case 3703: return &gFolderAppearanceIF;                     /* the Appearance folder, folder type 'appr' */
        case 3704: return &gFolderAppSupportIF;                     /* the Application Support folder, 'asup' */
        case 3705: return &gFolderApplicationsIF;                   /* the Applications folder, 'apps' */
        case 3706: return &gFolderColorSyncProfilesIF;           /* the ColorSync Profiles folder, folder type 'prof' */
        case 3707: return &gFolderContextualMenuItemsIF;         /* the Contextual Menu Items folder, 'cmnu' */
        case 3708: return &gFolderControlStripModulesIF;         /* the Control Strip Modules folder, 'cdis' */
        case 3709: return &gFolderDocumentsIF;                   /* the Documents folder, 'docs' */
        case 3713: return &gMonitorsSoundIF;                     /* the Monitors & Sound control panel, 'APPC' 'alav' */
        case 3712: return &gOpticalIF;                           /* an optical disc (CD, DVD) */
        case 3711: return &gFolderTemplatesIF;                   /* the Templates folder, 'tmpl' */
        case 3710: return &gControlStripModuleIF;                   /* the generic Control Strip module, type 'sdev' */
        case 3702: return &gHelpFolderIF;                           /* the Help folder, folder type 'fhlp' */
        case 3700: return &gSuitcaseIF;                             /* the generic suitcase, type 'suit' */
        case 3991: return &gDeskAccessoryIF;                        /* the generic desk accessory, the System fmap's dfil */
        case 3996: return &gApplicationIF;                          /* the generic application, the System fmap's APPL */
        default:   return NULL;
    }
}
const IconFamily* IconSys_AlertStop(void)     { return &gAlertStopIF; }
const IconFamily* IconSys_AlertNote(void)     { return &gAlertNoteIF; }
const IconFamily* IconSys_AlertDirtyStartup(void) { return &gAlertDirtyStartupIF; }
const IconFamily* IconSys_AlertCaution(void)  { return &gAlertCautionIF; }
const IconFamily* IconSys_ControlPanelsFolder(void) { return &gControlPanelsFolderIF; }
const IconFamily* IconSys_AppleMenuFolder(void) { return &gAppleMenuFolderIF; }
const IconFamily* IconSys_FontLwfn(void)      { return &gFontLwfnIF; }
const IconFamily* IconSys_DefaultVolume(void) { return &gVolumeIF; }
const IconFamily* IconSys_DefaultDoc(void)    { return &gDocIF; }
const IconFamily* IconSys_TrashEmpty(void)    { return &gTrashEmptyIF; }
const IconFamily* IconSys_TrashFull(void)     { return &gTrashFullIF; }

/* Additional system icons */
const IconFamily* IconSys_BatteryEmpty(void)  { return &gBatteryEmptyIF; }
const IconFamily* IconSys_Battery25(void)     { return &gBattery25IF; }
const IconFamily* IconSys_Battery50(void)     { return &gBattery50IF; }
const IconFamily* IconSys_BatteryFull(void)   { return &gBatteryFullIF; }
const IconFamily* IconSys_HardDisk(void)      { return &gHardDiskIF; }
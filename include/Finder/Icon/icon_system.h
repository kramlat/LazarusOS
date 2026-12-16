/* System Default Icons API */

#pragma once
#include "icon_types.h"

/* Get default icon families */
const IconFamily* IconSys_DefaultFolder(void);
const IconFamily* IconSys_SystemFolder(void);
const IconFamily* IconSys_FontsFolder(void);    /* the Fonts folder: ABC on a folder */
const IconFamily* IconSys_FontLwfn(void);       /* a PostScript font file: type 'LWFN' */
const IconFamily* IconSys_AppleMenuFolder(void); /* the Apple Menu Items folder: sun on a menu panel */
const IconFamily* IconSys_ControlPanelsFolder(void);   /* the Control Panels folder: a slider on a folder */
const IconFamily* IconSys_AlertStop(void);      /* StopAlert: red octagon, white hand (ICON 0) */
const IconFamily* IconSys_AlertNote(void);      /* NoteAlert: a face in profile, speaking (ICON 1) */
const IconFamily* IconSys_AlertDirtyStartup(void); /* the "not shut down properly" dialog: a disk, marked */
const IconFamily* IconSys_AlertCaution(void);   /* CautionAlert: yellow triangle, ! (ICON 2) */
const IconFamily* IconSys_ExtensionsFolder(void);   /* the Extensions folder: a puzzle piece on a folder */
const IconFamily* IconSys_HelpFolder(void);         /* the Help folder: a question mark on a folder */
const IconFamily* IconSys_Init(void);            /* default for an INIT (extension) when the creator is not known: the puzzle piece */
const IconFamily* IconSys_Appearance(void);     /* the Appearance control panel (APPC / creator 'apcp') */
const IconFamily* IconSys_ToolboxRom(void);       /* the Toolbox ROM file (type 'tbxi', creator 'chrp') */
const IconFamily* IconSys_ArtByID(int16_t id);    /* our own art for a System icon ID (the four clippings', -3800 to -3803, the generic application, -3996, and the generic desk accessory, -3991), NULL if none */
const IconFamily* IconSys_MonitorsSound(void);   /* the Monitors & Sound control panel ('APPC' 'alav') */
const IconFamily* IconSys_ControlPanel(void);   /* default for cdev / APPC when the creator is not known */
const IconFamily* IconSys_FontFile(void);       /* one font inside a suitcase: type 'tfil' */
const IconFamily* IconSys_FontSuitcase(void);   /* a font suitcase: type 'FFIL' */
const IconFamily* IconSys_Finder(void);       /* the Finder application: a flat monitor */
const IconFamily* IconSys_SystemFile(void);   /* the System file: a suitcase with the sun */
const IconFamily* IconSys_DefaultVolume(void);
const IconFamily* IconSys_DefaultDoc(void);

/* Trash icons */
const IconFamily* IconSys_TrashEmpty(void);
const IconFamily* IconSys_TrashFull(void);

/* Additional system icons */
const IconFamily* IconSys_BatteryEmpty(void);
const IconFamily* IconSys_Battery25(void);
const IconFamily* IconSys_Battery50(void);
const IconFamily* IconSys_BatteryFull(void);
const IconFamily* IconSys_HardDisk(void);
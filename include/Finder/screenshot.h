/* screenshot.h - the screenshot shortcuts: Command-Shift-3 / 4 / 5 / 6. */
#ifndef FINDER_SCREENSHOT_H
#define FINDER_SCREENSHOT_H
#include "SystemTypes.h"

typedef enum {
    kScreenshotScreenToClipboard,       /* Command-Shift-3: the whole desktop, onto the Clipboard */
    kScreenshotAreaToClipping,          /* Command-Shift-4: an area dragged out with a crosshair, into a picture clipping */
    kScreenshotAreaToClipboard,         /* Command-Shift-5: an area dragged out with a crosshair, onto the Clipboard */
    kScreenshotScreenToClipping         /* Command-Shift-6: the whole desktop, into a picture clipping */
} ScreenshotMode;

/* Which shot the Mac keyboard code of a key asks for (the 3, 4, 5 and 6 keys; the shifted characters are #, $, % and ^, so the
 * keys are recognised by their codes): true and the mode, or false for any other key. */
Boolean Screenshot_ModeForKey(UInt16 keyCode, ScreenshotMode* mode);

/* Take the shot. A picture clipping is a new "picture clipping" in the root folder of the boot volume; the Clipboard gets the same
 * picture as 'PICT'. The picture is a PICT, 8 bits per pixel in the standard Macintosh palette, PackBits-packed. The camera click
 * plays when the picture is made. The area modes show a crosshair and take the rectangle dragged out (Esc, or a click without a
 * drag, cancels). True when a picture was made. */
Boolean Screenshot_Take(ScreenshotMode mode);
#endif

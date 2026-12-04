#ifndef QUICKDRAW_CONSTANTS_H
#define QUICKDRAW_CONSTANTS_H

/* QuickDraw transfer modes */
#ifndef srcCopy
enum QuickDrawPatterns {
    srcCopy = 0,
    srcOr = 1,
    srcXor = 2,
    srcBic = 3,
    notSrcCopy = 4,
    notSrcOr = 5,
    notSrcXor = 6,
    notSrcBic = 7,
    patCopy = 8,
    patOr = 9,
    patXor = 10,
    patBic = 11,
    notPatCopy = 12,
    notPatOr = 13,
    notPatXor = 14,
    notPatBic = 15,
    blend = 32,
    addPin = 33,
    addOver = 34,
    subPin = 35,
    addMax = 37,
    adMax = 37,
    subOver = 38,
    adMin = 39,
    ditherCopy = 64,
    transparent = 36
};
#endif

/* Region Manager error codes */
#ifndef rgnOverflowErr
#define rgnOverflowErr -147
#endif

/* Additional error codes */
#ifndef insufficientStackErr
#define insufficientStackErr -149
#endif

/* Text styles - defined in SystemTypes.h */

/*
 * Direct RGB port colors (no alpha yet).
 *
 * A port's fgColor/bkColor normally holds one of the QuickDraw color codes below.
 * A value with QD_DIRECT_RGB_FLAG set instead carries a 24-bit RGB in its low
 * three bytes, so RGBForeColor/RGBBackColor work on any port, not only on a
 * color port. The byte above the flag is kept clear for alpha when that arrives.
 */
#define QD_DIRECT_RGB_FLAG      0x01000000
#define QD_DIRECT_RGB(r8, g8, b8) \
    ((SInt32)(QD_DIRECT_RGB_FLAG | ((UInt32)((r8) & 0xFF) << 16) | ((UInt32)((g8) & 0xFF) << 8) | (UInt32)((b8) & 0xFF)))
#define QD_IS_DIRECT_RGB(c)     (((UInt32)(c) & 0xFF000000u) == QD_DIRECT_RGB_FLAG)

/* Standard colors */
#ifndef blackColor
#define blackColor 33
#define whiteColor 30
#define redColor 205
#define greenColor 341
#define blueColor 409
#define cyanColor 273
#define magentaColor 137
#define yellowColor 69
#endif

/* GDevice flags */
#ifndef screenActive
#define screenActive 15
#define mainScreen 11
#define screenDevice 0
#define noDriver 1
#define clutType 0
#define fixedType 1
#define directType 2
#endif

/* Shape drawing verbs */
#ifndef frame
#define frame 0
#define paint 1
#define erase 2
#define invert 3
#define fill 4
#endif

#endif /* QUICKDRAW_CONSTANTS_H */
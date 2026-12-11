// #include "CompatibilityFix.h" // Removed
#include <string.h>
#include <stdio.h>
/*
 * ScrapFormats.c - Scrap Data Format Handling and Validation
 * System 7.1 Portable - Scrap Manager Component
 *
 * Implements data format detection, validation, and basic conversion
 * functionality for various Mac OS clipboard data types.
 */

#include <ctype.h>

#include "ScrapManager/ScrapFormats.h"
#include "ScrapManager/ScrapTypes.h"
#include "ScrapManager/ScrapManager.h"
#include "SystemTypes.h"
#include "System71StdLib.h"
#include "ScrapManager/ScrapLogging.h"
/* #include "ErrorCodes.h"
 - error codes in MacTypes.h */

/* Format registry structure */
typedef struct {
    ResType         type;
    Str255          description;
    Str255          fileExtension;
    UInt32        formatFlags;
    Boolean         isRegistered;
} FormatInfo;

/* Global format registry */
static FormatInfo gFormatRegistry[128];
static SInt16 gFormatCount = 0;
static Boolean gFormatsInitialized = false;

/* Internal function prototypes */
static void InitializeFormatRegistry(void);
static OSErr RegisterBuiltinFormats(void);
static FormatInfo *FindFormatInfo(ResType type);
static Boolean IsTextData(const void *data, SInt32 size);
static Boolean IsPICTData(const void *data, SInt32 size);
static Boolean IsSoundData(const void *data, SInt32 size);
static Boolean IsImageData(const void *data, SInt32 size);
static OSErr ValidateTextData(const void *data, SInt32 size);
static OSErr ValidatePICTData(const void *data, SInt32 size);
static OSErr ValidateSoundData(const void *data, SInt32 size);

/*
 * Format Detection and Validation
 */

ResType DetectScrapFormat(const void *data, SInt32 size)
{
    if (data == NULL || size <= 0) {
        return 0;
    }

    if (!gFormatsInitialized) {
        InitializeFormatRegistry();
    }

    /* Check for text data */
    if (IsTextData(data, size)) {
        return SCRAP_TYPE_TEXT;
    }

    /* Check for PICT data */
    if (IsPICTData(data, size)) {
        return SCRAP_TYPE_PICT;
    }

    /* Check for sound data */
    if (IsSoundData(data, size)) {
        return SCRAP_TYPE_SOUND;
    }

    /* Check for modern image formats */
    if (IsImageData(data, size)) {
        const UInt8 *bytes = (const UInt8 *)data;

        /* PNG signature */
        if (size >= 8 && memcmp(bytes, "\x89PNG\r\n\x1a\n", 8) == 0) {
            return SCRAP_TYPE_PNG;
        }

        /* JPEG signature */
        if (size >= 2 && bytes[0] == 0xFF && bytes[1] == 0xD8) {
            return SCRAP_TYPE_JPEG;
        }

        /* TIFF signatures */
        if (size >= 4) {
            if ((bytes[0] == 'I' && bytes[1] == 'I' && bytes[2] == 42 && bytes[3] == 0) ||
                (bytes[0] == 'M' && bytes[1] == 'M' && bytes[2] == 0 && bytes[3] == 42)) {
                return SCRAP_TYPE_TIFF;
            }
        }
    }

    /* Default to generic data */
    return 0;
}

OSErr ValidateFormatData(ResType type, const void *data, SInt32 size)
{
    if (data == NULL || size < 0) {
        return paramErr;
    }

    if (size == 0) {
        return noErr; /* Empty data is valid */
    }

    switch (type) {
        case SCRAP_TYPE_TEXT:
        case SCRAP_TYPE_UTF8:
        case SCRAP_TYPE_STRING:
            return ValidateTextData(data, size);

        case SCRAP_TYPE_PICT:
            return ValidatePICTData(data, size);

        case SCRAP_TYPE_SOUND:
            return ValidateSoundData(data, size);

        case SCRAP_TYPE_STYLE:
            /* Style data validation would go here */
            return noErr;

        case SCRAP_TYPE_PNG:
        case SCRAP_TYPE_JPEG:
        case SCRAP_TYPE_TIFF:
            /* Modern image format validation */
            return noErr;

        default:
            /* Unknown format - assume valid */
            return noErr;
    }
}

Boolean IsValidMacFormat(ResType type)
{
    if (!gFormatsInitialized) {
        InitializeFormatRegistry();
    }

    return (FindFormatInfo(type) != NULL);
}

Boolean FormatNeedsConversion(ResType sourceType, ResType destType)
{
    if (sourceType == destType) {
        return false;
    }

    /* Text formats that can be converted between each other */
    if ((sourceType == SCRAP_TYPE_TEXT && destType == SCRAP_TYPE_UTF8) ||
        (sourceType == SCRAP_TYPE_UTF8 && destType == SCRAP_TYPE_TEXT) ||
        (sourceType == SCRAP_TYPE_STRING && destType == SCRAP_TYPE_TEXT)) {
        return true;
    }

    /* Image formats that can be converted */
    if ((sourceType == SCRAP_TYPE_PICT &&
         (destType == SCRAP_TYPE_PNG || destType == SCRAP_TYPE_JPEG || destType == SCRAP_TYPE_TIFF)) ||
        ((sourceType == SCRAP_TYPE_PNG || sourceType == SCRAP_TYPE_JPEG || sourceType == SCRAP_TYPE_TIFF) &&
         destType == SCRAP_TYPE_PICT)) {
        return true;
    }

    return false;
}

void GetFormatDescription(ResType type, Str255 description)
{
    FormatInfo *info;

    if (!gFormatsInitialized) {
        InitializeFormatRegistry();
    }

    info = FindFormatInfo(type);
    if (info) {
        /* Validate Pascal string length to prevent buffer overflow */
        size_t len = info->description[0];
        if (len > 255) len = 255;
        memcpy(description, info->description, len + 1);
        return;
    }

    /* Generate description from type */
    char typeStr[5];
    typeStr[0] = (type >> 24) & 0xFF;
    typeStr[1] = (type >> 16) & 0xFF;
    typeStr[2] = (type >> 8) & 0xFF;
    typeStr[3] = type & 0xFF;
    typeStr[4] = '\0';

    snprintf((char *)&description[1], 254, "Unknown format '%s'", typeStr);
    description[0] = strlen((char *)&description[1]);
}

/*
 * Text Format Handling
 */

OSErr MacTextToUTF8(Handle macText, Handle *utf8Text)
{
    OSErr err = noErr;
    SInt32 macSize, utf8Size;
    char *macPtr, *utf8Ptr;

    if (macText == NULL || utf8Text == NULL) {
        return paramErr;
    }

    macSize = GetHandleSize(macText);
    if (macSize <= 0) {
        return paramErr;
    }

    /* Convert Mac Roman to UTF-8
     * ASCII (0x00-0x7F) maps directly (1 byte)
     * Mac Roman extended (0x80-0xFF) requires 2-3 byte UTF-8 encoding
     *
     * Worst case: every byte is 0x80-0xFF requiring 3 bytes each
     * Allocate 3x size to handle worst case, will resize down after conversion
     */
    utf8Size = macSize * 3;

    *utf8Text = NewHandle(utf8Size);
    if (*utf8Text == NULL) {
        return memFullErr;
    }

    HLock(macText);
    HLock(*utf8Text);

    macPtr = *macText;
    utf8Ptr = **utf8Text;

    /* Convert Mac Roman to UTF-8 character by character */
    SInt32 utf8Pos = 0;
    for (SInt32 i = 0; i < macSize; i++) {
        unsigned char ch = (unsigned char)macPtr[i];

        if (ch < 0x80) {
            /* ASCII: direct copy */
            utf8Ptr[utf8Pos++] = ch;
        } else {
            /* Mac Roman extended characters
             * Common mappings (subset for essential characters):
             * 0xA0 = dagger (U+2020) = E2 80 A0
             * 0xA9 = copyright (U+00A9) = C2 A9
             * 0xAE = registered (U+00AE) = C2 AE
             * 0xD0 = em dash (U+2014) = E2 80 94
             * 0xD1 = en dash (U+2013) = E2 80 93
             * 0xD2 = left quote (U+201C) = E2 80 9C
             * 0xD3 = right quote (U+201D) = E2 80 9D
             * 0xD4 = left single quote (U+2018) = E2 80 98
             * 0xD5 = right single quote (U+2019) = E2 80 99
             * Most 0x80-0xFF map to Latin-1 Supplement (U+0080-U+00FF)
             */

            /* For simplicity, map most Mac Roman high chars to Latin-1 */
            /* This covers 0xA0-0xFF range reasonably */
            UInt16 unicode = ch; /* Direct map for most chars */

            /* Special Mac Roman characters that need mapping */
            switch (ch) {
                case 0xD0: unicode = 0x2014; break; /* em dash */
                case 0xD1: unicode = 0x2013; break; /* en dash */
                case 0xD2: unicode = 0x201C; break; /* left double quote */
                case 0xD3: unicode = 0x201D; break; /* right double quote */
                case 0xD4: unicode = 0x2018; break; /* left single quote */
                case 0xD5: unicode = 0x2019; break; /* right single quote */
                /* Others use direct mapping */
            }

            /* Encode Unicode to UTF-8 */
            if (unicode < 0x80) {
                utf8Ptr[utf8Pos++] = (unsigned char)unicode;
            } else if (unicode < 0x800) {
                /* 2-byte encoding */
                utf8Ptr[utf8Pos++] = 0xC0 | (unicode >> 6);
                utf8Ptr[utf8Pos++] = 0x80 | (unicode & 0x3F);
            } else {
                /* 3-byte encoding */
                utf8Ptr[utf8Pos++] = 0xE0 | (unicode >> 12);
                utf8Ptr[utf8Pos++] = 0x80 | ((unicode >> 6) & 0x3F);
                utf8Ptr[utf8Pos++] = 0x80 | (unicode & 0x3F);
            }
        }
    }

    HUnlock(*utf8Text);
    HUnlock(macText);

    /* Resize handle to actual UTF-8 size */
    SetHandleSize(*utf8Text, utf8Pos);

    return noErr;
}

OSErr UTF8ToMacText(Handle utf8Text, Handle *macText)
{
    OSErr err = noErr;
    SInt32 utf8Size, macSize;
    char *utf8Ptr, *macPtr;

    if (utf8Text == NULL || macText == NULL) {
        return paramErr;
    }

    utf8Size = GetHandleSize(utf8Text);
    if (utf8Size <= 0) {
        return paramErr;
    }

    /* Convert UTF-8 to Mac Roman
     * UTF-8 can be 1-4 bytes per character, Mac Roman is always 1 byte
     * Allocate same size as UTF-8 (will be equal or smaller after conversion)
     */
    macSize = utf8Size;

    *macText = NewHandle(macSize);
    if (*macText == NULL) {
        return memFullErr;
    }

    HLock(utf8Text);
    HLock(*macText);

    utf8Ptr = *utf8Text;
    macPtr = **macText;

    /* Convert UTF-8 to Mac Roman character by character */
    SInt32 macPos = 0;
    SInt32 i = 0;
    while (i < utf8Size) {
        unsigned char ch = (unsigned char)utf8Ptr[i];

        if (ch < 0x80) {
            /* ASCII: direct copy */
            macPtr[macPos++] = ch;
            i++;
        } else if ((ch & 0xE0) == 0xC0) {
            /* 2-byte UTF-8 sequence */
            if (i + 1 >= utf8Size) break;

            UInt16 unicode = ((ch & 0x1F) << 6) | (utf8Ptr[i+1] & 0x3F);

            /* Map to Mac Roman (most Latin-1 chars map directly) */
            if (unicode < 0x100) {
                macPtr[macPos++] = (unsigned char)unicode;
            } else {
                /* Unmappable character, use question mark */
                macPtr[macPos++] = '?';
            }
            i += 2;
        } else if ((ch & 0xF0) == 0xE0) {
            /* 3-byte UTF-8 sequence */
            if (i + 2 >= utf8Size) break;

            UInt16 unicode = ((ch & 0x0F) << 12) |
                           ((utf8Ptr[i+1] & 0x3F) << 6) |
                           (utf8Ptr[i+2] & 0x3F);

            /* Map special Unicode characters back to Mac Roman */
            unsigned char macChar = '?';
            switch (unicode) {
                case 0x2014: macChar = 0xD0; break; /* em dash */
                case 0x2013: macChar = 0xD1; break; /* en dash */
                case 0x201C: macChar = 0xD2; break; /* left double quote */
                case 0x201D: macChar = 0xD3; break; /* right double quote */
                case 0x2018: macChar = 0xD4; break; /* left single quote */
                case 0x2019: macChar = 0xD5; break; /* right single quote */
                case 0x2020: macChar = 0xA0; break; /* dagger */
                /* Add more mappings as needed */
                default:
                    /* Unmappable, use question mark */
                    break;
            }
            macPtr[macPos++] = macChar;
            i += 3;
        } else if ((ch & 0xF8) == 0xF0) {
            /* 4-byte UTF-8 sequence - Mac Roman can't represent these */
            macPtr[macPos++] = '?';
            i += 4;
        } else {
            /* Invalid UTF-8, skip byte */
            i++;
        }
    }

    HUnlock(*macText);
    HUnlock(utf8Text);

    /* Resize handle to actual Mac Roman size */
    SetHandleSize(*macText, macPos);

    return noErr;
}

OSErr DetectTextEncoding(const void *data, SInt32 size, UInt32 *encoding)
{
    const UInt8 *bytes = (const UInt8 *)data;
    SInt32 i;
    Boolean hasHighBits = false;
    Boolean validUTF8 = true;

    if (data == NULL || size <= 0 || encoding == NULL) {
        return paramErr;
    }

    /* Check for UTF-8 BOM */
    if (size >= 3 && bytes[0] == 0xEF && bytes[1] == 0xBB && bytes[2] == 0xBF) {
        *encoding = FOURCC('u','t','f','8');
        return noErr;
    }

    /* Scan for high-bit characters and UTF-8 patterns */
    for (i = 0; i < size; i++) {
        if (bytes[i] > 127) {
            hasHighBits = true;

            /* Check for valid UTF-8 sequences */
            if ((bytes[i] & 0xE0) == 0xC0) { /* 2-byte sequence */
                if (i + 1 >= size || (bytes[i + 1] & 0xC0) != 0x80) {
                    validUTF8 = false;
                    break;
                }
                i++; /* Skip next byte */
            } else if ((bytes[i] & 0xF0) == 0xE0) { /* 3-byte sequence */
                if (i + 2 >= size || (bytes[i + 1] & 0xC0) != 0x80 || (bytes[i + 2] & 0xC0) != 0x80) {
                    validUTF8 = false;
                    break;
                }
                i += 2; /* Skip next two bytes */
            } else if ((bytes[i] & 0xF8) == 0xF0) { /* 4-byte sequence */
                if (i + 3 >= size || (bytes[i + 1] & 0xC0) != 0x80 ||
                    (bytes[i + 2] & 0xC0) != 0x80 || (bytes[i + 3] & 0xC0) != 0x80) {
                    validUTF8 = false;
                    break;
                }
                i += 3; /* Skip next three bytes */
            } else {
                validUTF8 = false;
                break;
            }
        }
    }

    if (!hasHighBits) {
        *encoding = FOURCC('a','s','c','i'); /* Pure ASCII */
    } else if (validUTF8) {
        *encoding = FOURCC('u','t','f','8'); /* Valid UTF-8 */
    } else {
        *encoding = FOURCC('m','a','c',' '); /* Assume Mac Roman */
    }

    return noErr;
}

/*
 * Format Registry Functions
 */

OSErr RegisterScrapFormat(ResType type, ConstStr255Param description,
                         ConstStr255Param fileExtension, UInt32 formatFlags)
{
    FormatInfo *info;

    if (!gFormatsInitialized) {
        InitializeFormatRegistry();
    }

    if (gFormatCount >= 128) {
        return scrapTooManyFormats;
    }

    /* Check if already registered */
    info = FindFormatInfo(type);
    if (info) {
        /* Update existing registration */
        if (description) {
            /* Validate Pascal string length to prevent buffer overflow */
            size_t len = description[0];
            if (len > 255) len = 255;
            memcpy(info->description, description, len + 1);
        }
        if (fileExtension) {
            size_t len = fileExtension[0];
            if (len > 255) len = 255;
            memcpy(info->fileExtension, fileExtension, len + 1);
        }
        info->formatFlags = formatFlags;
        return noErr;
    }

    /* Add new registration */
    info = &gFormatRegistry[gFormatCount];
    info->type = type;

    if (description) {
        size_t len = description[0];
        if (len > 255) len = 255;
        memcpy(info->description, description, len + 1);
    } else {
        info->description[0] = 0;
    }

    if (fileExtension) {
        size_t len = fileExtension[0];
        if (len > 255) len = 255;
        memcpy(info->fileExtension, fileExtension, len + 1);
    } else {
        info->fileExtension[0] = 0;
    }

    info->formatFlags = formatFlags;
    info->isRegistered = true;

    gFormatCount++;
    return noErr;
}

OSErr UnregisterScrapFormat(ResType type)
{
    SInt16 i, j;

    if (!gFormatsInitialized) {
        return scrapNoTypeError;
    }

    for (i = 0; i < gFormatCount; i++) {
        if (gFormatRegistry[i].type == type && gFormatRegistry[i].isRegistered) {
            /* Shift remaining entries down */
            for (j = i; j < gFormatCount - 1; j++) {
                gFormatRegistry[j] = gFormatRegistry[j + 1];
            }
            gFormatCount--;
            return noErr;
        }
    }

    return scrapNoTypeError;
}

OSErr GetFormatInfo(ResType type, Str255 description, Str255 fileExtension,
                   UInt32 *formatFlags)
{
    FormatInfo *info;

    if (!gFormatsInitialized) {
        InitializeFormatRegistry();
    }

    info = FindFormatInfo(type);
    if (!info) {
        return scrapNoTypeError;
    }

    if (description) {
        memcpy(description, info->description, info->description[0] + 1);
    }
    if (fileExtension) {
        memcpy(fileExtension, info->fileExtension, info->fileExtension[0] + 1);
    }
    if (formatFlags) {
        *formatFlags = info->formatFlags;
    }

    return noErr;
}

OSErr EnumerateFormats(ResType *types, SInt16 *count, SInt16 maxTypes)
{
    SInt16 i, actualCount = 0;

    if (!gFormatsInitialized) {
        InitializeFormatRegistry();
    }

    if (types == NULL || count == NULL) {
        return paramErr;
    }

    for (i = 0; i < gFormatCount && actualCount < maxTypes; i++) {
        if (gFormatRegistry[i].isRegistered) {
            types[actualCount] = gFormatRegistry[i].type;
            actualCount++;
        }
    }

    *count = actualCount;
    return noErr;
}

/*
 * Internal Helper Functions
 */

static void InitializeFormatRegistry(void)
{
    if (gFormatsInitialized) {
        return;
    }

    memset(gFormatRegistry, 0, sizeof(gFormatRegistry));
    gFormatCount = 0;

    RegisterBuiltinFormats();
    gFormatsInitialized = true;
}

static OSErr RegisterBuiltinFormats(void)
{
    /* Register standard Mac OS formats */
    RegisterScrapFormat(SCRAP_TYPE_TEXT, "\pPlain Text", "\ptxt", TEXT_FORMAT_PLAIN);
    RegisterScrapFormat(SCRAP_TYPE_PICT, "\pQuickDraw Picture", "\ppict", IMAGE_FORMAT_VECTOR);
    RegisterScrapFormat(SCRAP_TYPE_SOUND, "\pSound Resource", "\psnd", SOUND_FORMAT_COMPRESSED);
    RegisterScrapFormat(SCRAP_TYPE_STYLE, "\pStyle Information", "\pstyl", TEXT_FORMAT_STYLED);
    RegisterScrapFormat(SCRAP_TYPE_STRING, "\pPascal String", "\pstr", TEXT_FORMAT_PLAIN);
    RegisterScrapFormat(SCRAP_TYPE_ICON, "\pIcon", "\picn", IMAGE_FORMAT_BITMAP);

    /* Register modern formats */
    RegisterScrapFormat(SCRAP_TYPE_UTF8, "\pUTF-8 Text", "\putf8", TEXT_FORMAT_UNICODE);
    RegisterScrapFormat(SCRAP_TYPE_RTF, "\pRich Text Format", "\prtf", TEXT_FORMAT_MARKUP);
    RegisterScrapFormat(SCRAP_TYPE_HTML, "\pHTML Markup", "\phtml", TEXT_FORMAT_MARKUP);
    RegisterScrapFormat(SCRAP_TYPE_PNG, "\pPNG Image", "\ppng", IMAGE_FORMAT_BITMAP | IMAGE_FORMAT_COMPRESSED);
    RegisterScrapFormat(SCRAP_TYPE_JPEG, "\pJPEG Image", "\pjpg", IMAGE_FORMAT_BITMAP | IMAGE_FORMAT_COMPRESSED | IMAGE_FORMAT_LOSSY);
    RegisterScrapFormat(SCRAP_TYPE_TIFF, "\pTIFF Image", "\ptiff", IMAGE_FORMAT_BITMAP);

    return noErr;
}

static FormatInfo *FindFormatInfo(ResType type)
{
    SInt16 i;

    for (i = 0; i < gFormatCount; i++) {
        if (gFormatRegistry[i].type == type && gFormatRegistry[i].isRegistered) {
            return &gFormatRegistry[i];
        }
    }

    return NULL;
}

static Boolean IsTextData(const void *data, SInt32 size)
{
    const UInt8 *bytes = (const UInt8 *)data;
    SInt32 i;
    SInt32 printableCount = 0;

    if (size == 0) {
        return true; /* Empty data can be text */
    }

    /* Check for reasonable text characteristics */
    for (i = 0; i < size && i < 1024; i++) { /* Sample first 1K */
        UInt8 c = bytes[i];

        if (c == 0) {
            break; /* Null terminator suggests text */
        }

        if (isprint(c) || c == '\n' || c == '\r' || c == '\t') {
            printableCount++;
        }
    }

    /* Consider it text if most characters are printable */
    return (printableCount * 100 / (i ? i : 1)) > 80;
}

static Boolean IsPICTData(const void *data, SInt32 size)
{
    const UInt8 *bytes = (const UInt8 *)data;

    if (size < 10) {
        return false;
    }

    /* PICT files start with a size word, then a frame rectangle */
    /* This is a simplified check - real PICT validation is more complex */

    /* Check for reasonable frame rectangle values */
    SInt16 top = (bytes[2] << 8) | bytes[3];
    SInt16 left = (bytes[4] << 8) | bytes[5];
    SInt16 bottom = (bytes[6] << 8) | bytes[7];
    SInt16 right = (bytes[8] << 8) | bytes[9];

    return (top >= 0 && left >= 0 && bottom > top && right > left &&
            bottom - top < 32767 && right - left < 32767);
}

static Boolean IsSoundData(const void *data, SInt32 size)
{
    const UInt8 *bytes = (const UInt8 *)data;

    if (size < 20) {
        return false;
    }

    /* Check for sound resource header using same logic as ValidateSoundData
     * Sound resource format:
     * - Format type (2 bytes): 0x0001 or 0x0002
     * - Data type count (2 bytes): reasonable value
     * - Sample rate validation for format 1
     */

    /* Check format type (bytes 0-1) */
    UInt16 format = (bytes[0] << 8) | bytes[1];

    /* Valid formats: 0x0001 (standard) or 0x0002 (HyperCard) */
    if (format != 0x0001 && format != 0x0002) {
        return false;
    }

    /* Check data type count (bytes 2-3) */
    UInt16 typeCount = (bytes[2] << 8) | bytes[3];

    /* Type count should be reasonable (typically 1-16) */
    if (typeCount == 0 || typeCount > 100) {
        return false;
    }

    /* For format 1, validate sample rate if enough data */
    if (format == 0x0001 && size >= 8) {
        UInt32 sampleRate = (bytes[4] << 24) | (bytes[5] << 16) | (bytes[6] << 8) | bytes[7];
        UInt16 rateInt = sampleRate >> 16;

        /* Sample rate should be reasonable (1 kHz to 100 kHz) */
        if (rateInt < 1000 || rateInt > 100000) {
            return false;
        }
    }

    return true;  /* Looks like valid sound data */
}

static Boolean IsImageData(const void *data, SInt32 size)
{
    const UInt8 *bytes = (const UInt8 *)data;

    if (size < 8) {
        return false;
    }

    /* Check for common image signatures */

    /* PNG */
    if (memcmp(bytes, "\x89PNG\r\n\x1a\n", 8) == 0) {
        return true;
    }

    /* JPEG */
    if (bytes[0] == 0xFF && bytes[1] == 0xD8) {
        return true;
    }

    /* TIFF */
    if ((bytes[0] == 'I' && bytes[1] == 'I' && bytes[2] == 42 && bytes[3] == 0) ||
        (bytes[0] == 'M' && bytes[1] == 'M' && bytes[2] == 0 && bytes[3] == 42)) {
        return true;
    }

    return false;
}

static OSErr ValidateTextData(const void *data, SInt32 size)
{
    /* Text data is generally valid if it doesn't contain control characters
     * except for common whitespace characters (tab, newline, carriage return)
     *
     * Valid characters:
     * - Printable ASCII (0x20-0x7E)
     * - Tab (0x09)
     * - Newline (0x0A)
     * - Carriage return (0x0D)
     * - High-bit characters (0x80-0xFF) for extended ASCII/Mac Roman
     *
     * Invalid control characters (0x00-0x08, 0x0B-0x0C, 0x0E-0x1F) indicate
     * corrupted or binary data that isn't valid text.
     */

    if (!data || size <= 0) {
        return paramErr;
    }

    const unsigned char *text = (const unsigned char *)data;

    for (SInt32 i = 0; i < size; i++) {
        unsigned char ch = text[i];

        /* Allow common whitespace */
        if (ch == 0x09 || ch == 0x0A || ch == 0x0D) {
            continue;
        }

        /* Allow printable ASCII */
        if (ch >= 0x20 && ch <= 0x7E) {
            continue;
        }

        /* Allow high-bit characters (Mac Roman extended ASCII) */
        if (ch >= 0x80) {
            continue;
        }

        /* Reject control characters */
        return -1;  /* Invalid text data */
    }

    return noErr;
}

static OSErr ValidatePICTData(const void *data, SInt32 size)
{
    /* PICT validation checks for valid QuickDraw picture structure
     *
     * PICT format structure:
     * - Picture size (2 bytes) - always 0 for PICT version 2
     * - Picture frame rectangle (8 bytes)
     * - Version opcode (2 bytes):
     *   - 0x0011 = PICT version 2 (extended)
     *   - 0x1101 = PICT version 1 (obsolete)
     * - Header opcode 0x0C00 for version 2
     * - Drawing opcodes until end opcode 0x00FF
     *
     * Minimum valid PICT is ~12 bytes (size + frame + version + end)
     */

    if (!data || size < 12) {
        return paramErr;
    }

    const unsigned char *pict = (const unsigned char *)data;

    /* Check picture frame rectangle (bytes 2-9) is reasonable
     * Frame should have positive dimensions and not be absurdly large */
    /* Top-Left-Bottom-Right as signed 16-bit values */
    SInt16 top = (pict[2] << 8) | pict[3];
    SInt16 left = (pict[4] << 8) | pict[5];
    SInt16 bottom = (pict[6] << 8) | pict[7];
    SInt16 right = (pict[8] << 8) | pict[9];

    /* Validate frame dimensions */
    if (bottom <= top || right <= left) {
        return -1;  /* Invalid frame rectangle */
    }

    /* Check dimensions aren't absurdly large (> 32K pixels) */
    if ((bottom - top) > 32000 || (right - left) > 32000) {
        return -1;  /* Suspiciously large dimensions */
    }

    /* Check for version opcode at byte 10-11 */
    UInt16 version = (pict[10] << 8) | pict[11];

    /* Valid versions: 0x0011 (PICT v2) or 0x1101 (PICT v1) */
    if (version == 0x0011 || version == 0x1101) {
        return noErr;  /* Valid PICT signature */
    }

    /* Invalid or unknown PICT version */
    return -1;
}

static OSErr ValidateSoundData(const void *data, SInt32 size)
{
    /* Sound validation checks for valid 'snd ' resource structure
     *
     * Sound resource format:
     * - Format type (2 bytes):
     *   - 0x0001 = Standard sound header
     *   - 0x0002 = HyperCard sound header
     * - Data type count (2 bytes) - number of sound commands
     * - For format 1:
     *   - Sample rate (Fixed, 4 bytes)
     *   - Loop start (4 bytes)
     *   - Loop end (4 bytes)
     *   - Encoding (1 byte): 0x00=stdSH, 0xFF=extSH, 0xFE=cmpSH
     *   - Base frequency (1 byte)
     *   - Sample data follows
     *
     * Minimum valid sound is ~20 bytes (format + type count + header)
     */

    if (!data || size < 20) {
        return paramErr;
    }

    const unsigned char *snd = (const unsigned char *)data;

    /* Check format type (bytes 0-1) */
    UInt16 format = (snd[0] << 8) | snd[1];

    /* Valid formats: 0x0001 (standard) or 0x0002 (HyperCard) */
    if (format != 0x0001 && format != 0x0002) {
        return -1;  /* Invalid format */
    }

    /* Check data type count (bytes 2-3) */
    UInt16 typeCount = (snd[2] << 8) | snd[3];

    /* Type count should be reasonable (typically 1-16) */
    if (typeCount == 0 || typeCount > 100) {
        return -1;  /* Invalid type count */
    }

    /* For format 1, validate sample rate (bytes 4-7 as Fixed point) */
    if (format == 0x0001 && size >= 8) {
        UInt32 sampleRate = (snd[4] << 24) | (snd[5] << 16) | (snd[6] << 8) | snd[7];

        /* Sample rate should be reasonable (1 kHz to 100 kHz in fixed point)
         * Fixed point: high 16 bits = integer part */
        UInt16 rateInt = sampleRate >> 16;

        if (rateInt < 1000 || rateInt > 100000) {
            return -1;  /* Unreasonable sample rate */
        }
    }

    return noErr;
}

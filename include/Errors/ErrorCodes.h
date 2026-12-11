#ifndef ERROR_CODES_H
#define ERROR_CODES_H

#include "SystemTypes.h"
#include "MacTypes.h"

/* ScrapManager Error Codes */
#define scrapNoError            0       /* No error */
#define scrapNoTypeError        -102    /* No such scrap type */
#define scrapCorruptError       -103    /* Scrap data corrupt */
#define scrapConversionError    -104    /* Conversion failed */
#define scrapMemoryError        -108    /* Not enough memory for scrap */

/* QuickDraw Error Types */
typedef short QDErr;
typedef short RegionError;

/* Standard QD Error Codes */
#define qdNoError               0       /* No error */
#define qdMemoryError           -108    /* Not enough memory */
#define qdRegionTooBigError     -147    /* Region too complex */
#define qdPictureDataError      -148    /* Bad picture data */

/* Memory Manager Error Function */
OSErr MemError(void);

/* Zone Operation Results */
#define zoneOK                  0       /* Zone operation successful */
#define zoneError               -111    /* Generic zone error */

// System error codes
#define noErr 0
#define memFullErr -108
#define nilHandleErr -109
#define memWZErr -111
#define memPurErr -112

// IO error codes
#define dsIOCoreErr -1279
#define ioTimeout -1075
#define queueIsPaused -1076
#define queueOverflow -1077
#define tooManyRequests -1078

// File error codes
#define fnfErr -43
#define eofErr -39
#define posErr -40
#define wPrErr -44
#define fLckdErr -45
#define dirNFErr -120
#define nsvErr -35

#endif /* ERROR_CODES_H */

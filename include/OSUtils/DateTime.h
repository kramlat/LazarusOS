/* Declarations shared between DateTime and its users. */
#ifndef LAZARUS_DATETIME_H
#define LAZARUS_DATETIME_H

#include "SystemTypes.h"

/*
 * DateTimeRec structure (matches Inside Macintosh)
 */
typedef struct {
    SInt16 year;
    SInt16 month;
    SInt16 day;
    SInt16 hour;
    SInt16 minute;
    SInt16 second;
    SInt16 dayOfWeek;
} DateTimeRec;

extern void Date2Secs(const DateTimeRec *d, UInt32 *secs);
extern void GetDateTime(UInt32* secs);
extern void Secs2Date(UInt32 secs, DateTimeRec *d);

#endif /* LAZARUS_DATETIME_H */

/*
 * DateTime.c - Date and Time Utilities
 *
 * Implements Mac OS date and time functions for getting and setting the
 * system time. These are standard Toolbox utilities used throughout
 * the system and applications.
 *
 * Based on Inside Macintosh: Operating System Utilities
 */

#include "OSUtils/OSUtils.h"
#include "ControlPanels/SystemSettings.h"
#include "SystemTypes.h"
#include "System71StdLib.h"
#include <time.h>
#if defined(__x86_64__)
#include "Platform/x86_64/rtc.h"
#include "FileManager.h"
#include "OSUtils/DateTime.h"
#include "FileManager_Internal.h"
#endif

/* Debug logging */
#define DATETIME_DEBUG 0

#if DATETIME_DEBUG
#define DT_LOG(...) do { \
    char buf[256]; \
    snprintf(buf, sizeof(buf), "[DateTime] " __VA_ARGS__); \
    serial_puts(buf); \
} while(0)
#else
#define DT_LOG(...)
#endif

/* Mac epoch offset: difference between Mac epoch (1904) and Unix epoch (1970) */
#define MAC_EPOCH_OFFSET 2082844800UL

/* Forward declarations of helper functions from FileManager */


/*
 * GetDateTime - Get current date and time
 *
 * Returns the current date and time in seconds since midnight,
 * January 1, 1904 (Mac epoch). This is the standard Mac OS time format.
 *
 * Parameters:
 *   secs - Pointer to receive the current date/time
 *
 * Based on Inside Macintosh: Operating System Utilities, Chapter 4
 */
void GetDateTime(UInt32* secs) {
    if (!secs) {
        DT_LOG("GetDateTime: NULL pointer\n");
        return;
    }

    *secs = SystemClock_Now();      /* the hardware clock plus the offset the Date & Time panel sets */
    DT_LOG("GetDateTime: Returning %lu\n", (unsigned long)*secs);
}

/*
 * SetDateTime - Set the system date and time
 *
 * Sets the system's date and time: the clock the system shows becomes this one and keeps running. It is kept
 * as an offset from the hardware clock (saved with the Date & Time panel's settings, so it survives a restart);
 * the hardware clock itself is never written.
 *
 * Parameters:
 *   secs - New date/time in seconds since midnight, January 1, 1904
 *
 * Based on Inside Macintosh: Operating System Utilities, Chapter 4
 */
void SetDateTime(UInt32 secs) {
    SystemClock_Set(secs);
    DT_LOG("SetDateTime: Set time to %lu\n", (unsigned long)secs);
}

/*
 * ReadDateTime - Read the system date and time
 *
 * Identical to GetDateTime - reads the current date and time.
 * This function exists for compatibility with older code.
 *
 * Parameters:
 *   secs - Pointer to receive the current date/time
 *
 * Based on Inside Macintosh: Operating System Utilities, Chapter 4
 */
void ReadDateTime(UInt32* secs) {
    /* ReadDateTime is just an alias for GetDateTime */
    GetDateTime(secs);
}

/*
 * InitDateTime - Initialize date/time system
 *
 * Called during system initialization to set up the date/time system.
 */
void InitDateTime(void) {
    /* Get initial time from system */
    UInt32 currentTime = DateTime_Current();

    (void)currentTime;  /* Used only in debug logging */
    DT_LOG("InitDateTime: System time initialized to %lu\n",
           (unsigned long)currentTime);

#if defined(__x86_64__)
    static Boolean logged_rtc = false;
    if (!logged_rtc) {
        rtc_datetime_t dt;
        if (rtc_read_datetime(&dt)) {
            serial_printf("[RTC] %04u-%02u-%02u %02u:%02u:%02u\n",
                          dt.year, dt.month, dt.day, dt.hour, dt.minute, dt.second);
        } else {
            serial_puts("[RTC] read failed\n");
        }
        logged_rtc = true;
    }
#endif
}

/* Forward declarations */
void SecondsToDate(UInt32 secs, DateTimeRec *d);
void DateToSeconds(const DateTimeRec *d, UInt32 *secs);

void Secs2Date(UInt32 secs, DateTimeRec *d) {
    if (!d) return;

    UInt32 totalDays = secs / 86400;
    UInt32 secsInDay = secs % 86400;

    d->hour = (SInt16)(secsInDay / 3600);
    d->minute = (SInt16)((secsInDay % 3600) / 60);
    d->second = (SInt16)(secsInDay % 60);

    /* Day of week: Jan 1, 1904 was a Friday (dayOfWeek=6) */
    d->dayOfWeek = (SInt16)((totalDays + 6) % 7) + 1;

    /* Calculate year from days since 1904-01-01 */
    SInt16 year = 1904;
    for (;;) {
        SInt16 diy = 365;
        if ((year % 4 == 0 && year % 100 != 0) || year % 400 == 0) diy = 366;
        if (totalDays < (UInt32)diy) break;
        totalDays -= (UInt32)diy;
        year++;
    }
    d->year = year;

    /* Calculate month and day */
    static const SInt16 daysInMonth[] = {31,28,31,30,31,30,31,31,30,31,30,31};
    SInt16 month;
    for (month = 0; month < 12; month++) {
        SInt16 dim = daysInMonth[month];
        if (month == 1 && ((year % 4 == 0 && year % 100 != 0) || year % 400 == 0))
            dim = 29;
        if (totalDays < (UInt32)dim) break;
        totalDays -= (UInt32)dim;
    }
    d->month = month + 1;
    d->day = (SInt16)totalDays + 1;
}

/* Alias for compatibility */
void SecondsToDate(UInt32 secs, DateTimeRec *d) {
    Secs2Date(secs, d);
}

/*
 * Date2Secs - Convert DateTimeRec to Mac epoch seconds
 * (Also known as DateToSeconds in some headers)
 */
void Date2Secs(const DateTimeRec *d, UInt32 *secs) {
    if (!d || !secs) return;

    static const SInt16 daysInMonth[] = {31,28,31,30,31,30,31,31,30,31,30,31};

    UInt32 totalDays = 0;

    /* Count days from 1904 to target year */
    for (SInt16 y = 1904; y < d->year; y++) {
        totalDays += 365;
        if ((y % 4 == 0 && y % 100 != 0) || y % 400 == 0) totalDays++;
    }

    /* Add days for months in target year */
    for (SInt16 m = 0; m < d->month - 1 && m < 12; m++) {
        totalDays += daysInMonth[m];
        if (m == 1 && ((d->year % 4 == 0 && d->year % 100 != 0) || d->year % 400 == 0))
            totalDays++;
    }

    /* Add days within month */
    totalDays += (d->day - 1);

    *secs = totalDays * 86400 + d->hour * 3600 + d->minute * 60 + d->second;
}

/* Alias for compatibility */
void DateToSeconds(const DateTimeRec *d, UInt32 *secs) {
    Date2Secs(d, secs);
}

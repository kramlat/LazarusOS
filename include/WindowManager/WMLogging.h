#ifndef WINDOWMANAGER_WMLOGGING_H
#define WINDOWMANAGER_WMLOGGING_H

#include "System71StdLib.h"

/* WM logging is compiled out, but its arguments stay type-checked and count as used:
 * a macro that expands to nothing discards them, which hides format mistakes and
 * leaves variables that exist only to be logged looking unused. */
#define WM_LOG_DISCARD(fmt, ...) do { if (0) serial_printf(fmt, ##__VA_ARGS__); } while (0)
#define WM_LOG_TRACE(fmt, ...) WM_LOG_DISCARD(fmt, ##__VA_ARGS__)
#define WM_LOG_DEBUG(fmt, ...) WM_LOG_DISCARD(fmt, ##__VA_ARGS__)
#define WM_DEBUG(fmt, ...)     WM_LOG_DISCARD(fmt, ##__VA_ARGS__)
#define WM_LOG_INFO(fmt, ...)  WM_LOG_DISCARD(fmt, ##__VA_ARGS__)
#define WM_LOG_WARN(fmt, ...)  WM_LOG_DISCARD(fmt, ##__VA_ARGS__)
#define WM_LOG_ERROR(fmt, ...) WM_LOG_DISCARD(fmt, ##__VA_ARGS__)

#endif /* WINDOWMANAGER_WMLOGGING_H */

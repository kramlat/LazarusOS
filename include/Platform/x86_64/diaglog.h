/* diaglog.h - the driver log memory and the no-input on-screen report. */
#ifndef INCLUDE_PLATFORM_X86_64_DIAGLOG_H
#define INCLUDE_PLATFORM_X86_64_DIAGLOG_H
void DiagLog_Tap(const char* s);                                   /* from serial_puts: keeps driver lines */
void DiagOverlay_Tick(int inputPresent, unsigned ticks);           /* from the main loop */
void DiagLog_Flush(unsigned ticks);                                  /* from the main loop: the log to the file "debug" */
#endif

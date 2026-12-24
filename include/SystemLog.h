/* SystemLog.h - the system's log levels and modules, and the serial logger. (Moved out of System71StdLib.h.) */
#ifndef SYSTEMLOG_H
#define SYSTEMLOG_H

typedef enum {
    kLogLevelError = 0,
    kLogLevelWarn,
    kLogLevelInfo,
    kLogLevelDebug,
    kLogLevelTrace
} SystemLogLevel;

typedef enum {
    kLogModuleGeneral = 0,
    kLogModuleDesktop,
    kLogModuleEvent,
    kLogModuleFinder,
    kLogModuleFileSystem,
    kLogModuleWindow,
    kLogModuleMenu,
    kLogModuleDialog,
    kLogModuleControl,
    kLogModuleFont,
    kLogModuleSound,
    kLogModuleResource,
    kLogModuleStandardFile,
    kLogModuleListManager,
    kLogModuleSystem,
    kLogModuleTextEdit,
    kLogModulePlatform,
    kLogModuleScrap,
    kLogModuleMemory,
    kLogModuleProcess,
    kLogModuleSegmentLoader,
    kLogModuleCPU,
    kLogModuleCount
} SystemLogModule;

void SysLogSetGlobalLevel(SystemLogLevel level);
SystemLogLevel SysLogGetGlobalLevel(void);
void SysLogSetModuleLevel(SystemLogModule module, SystemLogLevel level);
SystemLogLevel SysLogGetModuleLevel(SystemLogModule module);
const char* SysLogModuleName(SystemLogModule module);
void serial_logf(SystemLogModule module, SystemLogLevel level, const char* fmt, ...)
    __attribute__((format(printf, 3, 4)));

#endif /* SYSTEMLOG_H */

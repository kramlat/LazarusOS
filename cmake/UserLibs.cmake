# What the ring-3 shared libraries import from each other (the rest comes from InterfaceLib, the system): "symbol=Library".
# POSIXLib takes its memory from MemoryLib.
set(LZ_POSIXLIB_IMPORTS NewPtr=MemoryLib DisposePtr=MemoryLib GetPtrSize=MemoryLib)
# What a program that uses POSIXLib or CarbonLib imports from them (CarbonLib also stands for the classic calls: it falls back to InterfaceLib).
set(LZ_POSIXLIB_USES strlen=POSIXLib strcpy=POSIXLib strcat=POSIXLib strcmp=POSIXLib strchr=POSIXLib strstr=POSIXLib memcpy=POSIXLib memset=POSIXLib memcmp=POSIXLib toupper=POSIXLib
    atoi=POSIXLib strtol=POSIXLib malloc=POSIXLib calloc=POSIXLib realloc=POSIXLib free=POSIXLib qsort=POSIXLib)
set(LZ_CARBONLIB_USES GetWindowPort=CarbonLib GetWindowFromPort=CarbonLib GetPortBounds=CarbonLib InvalWindowRect=CarbonLib CopyCStringToPascal=CarbonLib CopyPascalStringToC=CarbonLib PLstrlen=CarbonLib PLstrcmp=CarbonLib PLstrcat=CarbonLib InvalRect=CarbonLib)
set(LZ_RESOURCELIB_IMPORTS NewHandle=MemoryLib DisposeHandle=MemoryLib GetHandleSize=MemoryLib NewPtr=MemoryLib DisposePtr=MemoryLib)
# Everything a program that uses both libraries imports from them.
set(LZ_USERLIB_IMPORTS ${LZ_RESOURCELIB_IMPORTS}
    SetHandleSize=MemoryLib NewHandleClear=MemoryLib GetPtrSize=MemoryLib HLock=MemoryLib HUnlock=MemoryLib BlockMove=MemoryLib
    BlockMoveData=MemoryLib MemError=MemoryLib FreeMem=MemoryLib MaxMem=MemoryLib NewHandle=MemoryLib
    ResError=ResourceLib CurResFile=ResourceLib UseResFile=ResourceLib HOpenResFile=ResourceLib OpenResFile=ResourceLib
    HCreateResFile=ResourceLib FSpOpenResFile=ResourceLib FSpCreateResFile=ResourceLib Get1Resource=ResourceLib GetResource=ResourceLib
    GetNamedResource=ResourceLib Count1Resources=ResourceLib CountResources=ResourceLib Get1IndResource=ResourceLib
    GetIndResource=ResourceLib GetResEntry=ResourceLib LoadResource=ResourceLib GetResInfo=ResourceLib GetResAttrs=ResourceLib
    GetResourceSizeOnDisk=ResourceLib SizeResource=ResourceLib ChangedResource=ResourceLib WriteResource=ResourceLib
    ReleaseResource=ResourceLib AddResource=ResourceLib RemoveResource=ResourceLib SetResInfo=ResourceLib UpdateResFile=ResourceLib
    CloseResFile=ResourceLib)

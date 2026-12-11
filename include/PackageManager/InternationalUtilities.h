/* Declarations shared between InternationalUtilities and its users. */
#ifndef LAZARUS_INTERNATIONALUTILITIES_H
#define LAZARUS_INTERNATIONALUTILITIES_H

#include "SystemTypes.h"

extern void IUClearCache(void);
extern Handle IUGetIntl(SInt16 theID);
extern Boolean IUMetric(void);
extern void IUSetIntl(SInt16 refNum, SInt16 theID, const void* intlParam);

#endif /* LAZARUS_INTERNATIONALUTILITIES_H */

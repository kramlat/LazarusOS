/* Declarations shared between finder_alias and its users. */
#ifndef LAZARUS_FINDER_ALIAS_H
#define LAZARUS_FINDER_ALIAS_H

#include "SystemTypes.h"

extern Boolean Finder_CreateAliasFile(VRefNum, DirID, const char*, const CatEntry*, FileID*);
extern Boolean Finder_CreateAliasFileTo(VRefNum, DirID, const char*, VRefNum, const CatEntry*, FileID*);
extern Boolean Finder_ResolveAlias(VRefNum, FileID, CatEntry*);

#endif /* LAZARUS_FINDER_ALIAS_H */

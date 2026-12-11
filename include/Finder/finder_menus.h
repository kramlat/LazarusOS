/* The Finder's menus, built from the System file's 'fmn2' resources. */
#ifndef LAZARUS_FINDER_MENUS_H
#define LAZARUS_FINDER_MENUS_H

#include "SystemTypes.h"

/* Builds menu `id` from its 'fmn2'. NULL if the System file has none. */
MenuHandle FinderMenu_Load(short id);

#endif /* LAZARUS_FINDER_MENUS_H */

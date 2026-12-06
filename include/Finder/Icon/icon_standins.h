#pragma once
/* Temporary stand-in icons (see scripts/gen_icon_standins.pl). Consulted only
 * after the imported icon table misses. IDs are matched by magnitude. */
#include <stdint.h>
#include <stdbool.h>
#include "Finder/Icon/icon_types.h"

bool IconStandIn_Find(int16_t id, IconFamily* out);

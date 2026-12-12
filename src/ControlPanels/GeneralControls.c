/* GeneralControls.c - the General Controls settings: the panel's slice of ControlPanels/SystemSettings. */
#include "ControlPanels/GeneralControls.h"
#include "ControlPanels/SystemSettings.h"

long GeneralControls_Get(long key) { return SystemSettings_Get(SETTING_KEY(kPanelGeneral, key)); }
long GeneralControls_Set(long key, long value) { return SystemSettings_Set(SETTING_KEY(kPanelGeneral, key), value); }

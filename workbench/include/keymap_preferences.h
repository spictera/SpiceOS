#ifndef WB_KEYMAP_PREFERENCES_H
#define WB_KEYMAP_PREFERENCES_H
#include "libraries/keymap/keymap.h"
void WB_KeymapLoad(void);
KeymapLayout WB_KeymapLayout(void);
/* Applies immediately; returns 1 if the user's file was also saved. */
int WB_KeymapSetLayout(KeymapLayout);
void WB_KeymapApplyLayout(KeymapLayout);
#endif

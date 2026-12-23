#pragma once

#ifdef __APPLE__
#ifdef __cplusplus
extern "C"
#endif
void MacWindow_CoverScreen(int cover); // 1: hide the menu bar and the Dock while the game is the active app, 0: normal
#endif

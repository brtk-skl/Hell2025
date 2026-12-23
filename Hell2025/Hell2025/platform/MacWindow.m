// The game covers the screen with a borderless window of normal level. macOS keeps the menu bar and the Dock above such
// a window, so they have to be hidden. This only applies while the game is the active app: with Cmd+Tab both come back
// and other windows can cover the game. They also come back when the game ends or crashes.
#include "MacWindow.h"

#import <AppKit/AppKit.h>

void MacWindow_CoverScreen(int cover) {
    @autoreleasepool {
        [NSApp setPresentationOptions:cover ? (NSApplicationPresentationHideDock | NSApplicationPresentationHideMenuBar)
                                            : NSApplicationPresentationDefault];
    }
}

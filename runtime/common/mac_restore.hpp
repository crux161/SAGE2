// SPDX-License-Identifier: Apache-2.0
#pragma once
#ifdef __APPLE__
#include <CoreFoundation/CoreFoundation.h>
#endif

namespace sage2::window {
// After a crash or a kill macOS asks whether to reopen the old windows, and that modal dialog blocks
// the event loop before the first frame. Nothing here uses macOS window state, so opt out of it.
inline void ignore_saved_windows() {
#ifdef __APPLE__
    CFPreferencesSetAppValue(CFSTR("ApplePersistenceIgnoreState"), kCFBooleanTrue, kCFPreferencesCurrentApplication);
#endif
}
}

// SPDX-License-Identifier: BSD-3-Clause
#import <AppKit/AppKit.h>

bool macosReducedMotion() {
    return NSWorkspace.sharedWorkspace.accessibilityDisplayShouldReduceMotion;
}

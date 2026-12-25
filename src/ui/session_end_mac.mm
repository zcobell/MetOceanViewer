// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The one Objective-C++ file: Qt does not tell why the application is asked to
// quit, and only the system's quit event does.

#include "mov/ui/session_end.hpp"

#import <CoreServices/CoreServices.h>
#import <Foundation/Foundation.h>

namespace mov::ui {

bool quit_ends_session() {
  // None for a quit of our own (Qt.quit(), the application menu). The Dock's
  // has no reason; a log out, restart or shutdown has.
  NSAppleEventDescriptor* const event =
      [[NSAppleEventManager sharedAppleEventManager] currentAppleEvent];
  NSAppleEventDescriptor* const reason =
      [event attributeDescriptorForKeyword:kAEQuitReason];
  if (reason == nil) {
    return false;
  }
  // The other reason: every application is asked to quit, the session stays.
  return [reason typeCodeValue] != kAEQuitAll and
         [reason enumCodeValue] != kAEQuitAll;
}

}  // namespace mov::ui

// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The one Objective-C++ file: Qt does not tell why the application is asked to
// quit, and only the system's quit event does. It reads the reason;
// ends_session judges it.

#include "mov/ui/session_end.hpp"

#include <cstdint>
#include <optional>

#import <CoreServices/CoreServices.h>
#import <Foundation/Foundation.h>

#include "mac_quit_reasons.hpp"

namespace mov::ui {

static_assert(mac_quit_reasons::quit_all == kAEQuitAll);
static_assert(mac_quit_reasons::shut_down == kAEShutDown);
static_assert(mac_quit_reasons::restart == kAERestart);
static_assert(mac_quit_reasons::really_log_out == kAEReallyLogOut);
static_assert(mac_quit_reasons::log_out == kAELogOut);
static_assert(mac_quit_reasons::show_restart_dialog == kAEShowRestartDialog);
static_assert(mac_quit_reasons::show_shutdown_dialog == kAEShowShutdownDialog);

std::optional<std::uint32_t> mac_quit_reason() {
  // No event for a quit of our own (Qt.quit(), the application menu).
  NSAppleEventDescriptor* const event =
      [[NSAppleEventManager sharedAppleEventManager] currentAppleEvent];
  // An attribute of the event in practice; Apple's header calls it a parameter.
  NSAppleEventDescriptor* reason =
      [event attributeDescriptorForKeyword:kAEQuitReason];
  if (reason == nil) {
    reason = [event paramDescriptorForKeyword:kAEQuitReason];
  }
  if (reason == nil) {
    return std::nullopt;
  }
  // The header does not say whether the code comes as a type or as an
  // enumerator; asked for the wrong one the descriptor gives 0.
  const OSType as_type = [reason typeCodeValue];
  return as_type != 0 ? as_type : [reason enumCodeValue];
}

}  // namespace mov::ui

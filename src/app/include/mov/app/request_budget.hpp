// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <cstddef>

namespace mov::app {

/// The requests that may be sent for what a session file asks before the user
/// asks for anything. A file can come from anybody, and can ask for years of
/// minutes of every station it has: thousands of requests to a service, in the
/// user's name and with the user's key.
class RequestBudget {
 public:
  /// Enough for a selected station, a run's gauge and all compared stations
  /// over some days, or for one of them over a year. PROVISIONAL.
  static constexpr std::size_t whole = 30;

  /// Takes `requests` of what is left; false, and none taken, when that is
  /// less.
  [[nodiscard]] constexpr bool take(std::size_t requests) noexcept {
    if (requests > left_) {
      return false;
    }
    left_ -= requests;
    return true;
  }

 private:
  std::size_t left_ = whole;
};

}  // namespace mov::app

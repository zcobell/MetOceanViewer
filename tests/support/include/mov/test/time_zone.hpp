// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// The zone of the process under a test's control.

#include <cstdlib>
#include <ctime>
#include <optional>
#include <string>

#include "mov/test/env.hpp"

namespace mov::test {

/// Sets TZ, the zone of the process, for its lifetime and restores it after.
class ScopedTimeZone {
 public:
  explicit ScopedTimeZone(const char* zone) : previous_{env("TZ")} {
    set(zone);
  }
  ScopedTimeZone(const ScopedTimeZone&) = delete;
  ScopedTimeZone& operator=(const ScopedTimeZone&) = delete;
  ScopedTimeZone(ScopedTimeZone&&) = delete;
  ScopedTimeZone& operator=(ScopedTimeZone&&) = delete;
  ~ScopedTimeZone() { set(previous_ ? previous_->c_str() : nullptr); }

 private:
  static void set(const char* zone) {
#ifdef _WIN32
    _putenv_s("TZ", zone ? zone : "");
    _tzset();
#else
    if (zone != nullptr) {
      ::setenv("TZ", zone, 1);
    } else {
      ::unsetenv("TZ");
    }
    ::tzset();
#endif
  }

  std::optional<std::string> previous_;
};

}  // namespace mov::test

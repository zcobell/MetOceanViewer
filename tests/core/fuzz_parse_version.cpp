// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// libFuzzer target: neither parser may crash, to_string must write what they
// accept as it was, a pre-release must come before its release, and
// parse_running_version must read what parse_version does, and besides that
// only development builds.

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <variant>

#include "mov/core/version.hpp"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data,
                                      std::size_t size);

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data,
                                      std::size_t size) {
  const std::string text(data, data + size);
  const auto running = mov::core::parse_running_version(text);
  if (running and mov::core::to_string(*running) != text) {
    std::abort();
  }
  const auto parsed = mov::core::parse_version(text);
  const bool runs_a_version =
      running and std::holds_alternative<mov::core::VersionNumber>(*running);
  if (runs_a_version != parsed.has_value()) {
    std::abort();
  }
  if (not parsed) {
    return 0;
  }
  if (mov::core::to_string(*parsed) != text) {
    std::abort();
  }
  auto release = *parsed;
  release.pre_release.reset();
  if ((*parsed < release) != parsed->pre_release.has_value()) {
    std::abort();
  }
  return 0;
}

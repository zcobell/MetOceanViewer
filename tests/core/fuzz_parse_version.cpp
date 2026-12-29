// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// libFuzzer target: parse_version must never crash, and whatever it accepts
// must survive a format/parse round trip, and a pre-release must come before
// its release.

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <string>

#include "mov/core/version.hpp"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data,
                                      std::size_t size);

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data,
                                      std::size_t size) {
  const std::string text(data, data + size);
  const auto parsed = mov::core::parse_version(text);
  if (not parsed) {
    return 0;
  }
  if (mov::core::parse_version(mov::core::to_string(*parsed)) != parsed) {
    std::abort();
  }
  auto release = *parsed;
  release.pre_release.reset();
  if ((*parsed < release) != parsed->pre_release.has_value()) {
    std::abort();
  }
  return 0;
}

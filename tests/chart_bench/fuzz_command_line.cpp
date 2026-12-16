// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// libFuzzer target: parse_command_line, the chart benchmark's only parser of
// outside input, must never crash, and
//  - it accepts, or names the argument at fault: an error is never empty;
//  - what it accepts keeps its bounds (1 to 5 series, at least 2 points,
//    at least one scenario, parts and frame, a window of 200 px or more).
// The input is split on NUL bytes into arguments.

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <span>
#include <string_view>
#include <variant>
#include <vector>

#include "bench_core.hpp"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data,
                                      std::size_t size);

namespace {

namespace bench = mov::bench;

[[noreturn]] void fail() { std::abort(); }

void check(const bench::Options& options) {
  if (options.scenarios.empty() or options.parts.empty() or
      options.frames == 0 or options.runs == 0 or options.size.width < 200 or
      options.size.height < 200) {
    fail();
  }
  for (const bench::Scenario& s : options.scenarios) {
    if (s.series < 1 or s.series > bench::max_series or s.points < 2) {
      fail();
    }
  }
}

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data,
                                      std::size_t size) {
  const std::span bytes{data, size};
  std::vector<std::string_view> args;
  std::size_t begin = 0;
  for (std::size_t i = 0; i <= bytes.size(); ++i) {
    if (i == bytes.size() or bytes[i] == 0) {
      // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
      args.emplace_back(reinterpret_cast<const char*>(bytes.data()) + begin,
                        i - begin);
      begin = i + 1;
    }
  }
  const auto command = bench::parse_command_line(args);
  if (not command) {
    if (command.error().empty()) {
      fail();
    }
    return 0;
  }
  if (const auto* const options = std::get_if<bench::Options>(&*command)) {
    check(*options);
  }
  return 0;
}

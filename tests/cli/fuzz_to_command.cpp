// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// libFuzzer target: the command line parser. The input is the arguments,
// separated by NUL bytes. to_command must never crash, a usage error must
// render without a control byte, and a command must be the same when parsed
// twice.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <string_view>
#include <vector>

#include "mov/cli/describe.hpp"
#include "mov/cli/to_command.hpp"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data,
                                      std::size_t size);

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data,
                                      std::size_t size) {
  constexpr std::size_t max_args = 64;
  const std::string bytes(data, data + size);
  const std::string_view text{bytes};
  std::vector<std::string_view> args;
  std::size_t start = 0;
  while (start <= text.size() and args.size() < max_args) {
    const std::size_t end = text.find('\0', start);
    const std::size_t stop = end == std::string_view::npos ? text.size() : end;
    args.push_back(text.substr(start, stop - start));
    start = stop + 1;
  }
  const auto command = mov::cli::to_command(args);
  static_cast<void>(mov::cli::requested_diagnostics(args));
  if (not command) {
    // The message is printable: no control byte reaches the terminal.
    const std::string message = mov::cli::describe(command.error()).message;
    const bool control = std::ranges::any_of(
        message, [](char c) { return static_cast<unsigned char>(c) < 0x20U; });
    if (message.empty() or control) {
      std::abort();
    }
    return 0;
  }
  if (mov::cli::to_command(args) != command) {
    std::abort();
  }
  return 0;
}

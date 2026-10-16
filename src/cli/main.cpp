// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// metocean-data: the arguments, the terminal and the clock, handed to run().

#include <chrono>
#include <cstddef>
#include <exception>
#include <format>
#include <span>
#include <string_view>
#include <vector>

#include "mov/cli/run.hpp"
#include "mov/cli/terminal.hpp"
#include "mov/core/stop_token.hpp"

int main(int argc, char* argv[]) {
  namespace terminal = mov::cli::terminal;
  terminal::install_handlers();
  try {
    std::vector<std::string_view> args;
    if (argc > 1) {
      for (const char* arg :
           std::span{argv, static_cast<std::size_t>(argc)}.subspan(1)) {
        args.emplace_back(arg);
      }
    }
    const mov::cli::Services services{
        .write_stdout = terminal::write_stdout,
        .write_stderr = terminal::write_stderr,
        .interrupted = mov::core::StopToken{terminal::interrupt_requested},
        .now =
            [] {
              return std::chrono::floor<std::chrono::seconds>(
                  std::chrono::system_clock::now());
            },
    };
    return mov::cli::run(args, services);
  } catch (const std::exception& e) {
    terminal::write_stderr(std::format("metocean-data: error: {}\n", e.what()));
  } catch (...) {
    terminal::write_stderr("metocean-data: error: unknown exception\n");
  }
  return 1;
}

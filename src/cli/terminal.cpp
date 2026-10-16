// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/cli/terminal.hpp"

#include <atomic>
#include <cerrno>
#include <cstddef>
#include <cstdlib>
#include <expected>
#include <string_view>
#include <system_error>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN  // NOLINT(cppcoreguidelines-macro-usage)
#endif
#ifndef NOMINMAX
#define NOMINMAX  // NOLINT(cppcoreguidelines-macro-usage)
#endif
#include <fcntl.h>
#include <io.h>
#include <windows.h>

#include <climits>
#else
#include <unistd.h>

#include <csignal>
#endif

namespace mov::cli::terminal {

namespace {

// Interrupts seen. A signal handler may touch only lock-free atomics.
std::atomic<int> interrupts{0};
static_assert(std::atomic<int>::is_always_lock_free);

// The exit code of an interrupted run (outcome.hpp), for the second
// interrupt, which cannot wait for the run to unwind.
constexpr int interrupted_exit_code = 130;

#if defined(_WIN32)

BOOL WINAPI on_console_event(DWORD event) {
  if (event != CTRL_C_EVENT and event != CTRL_BREAK_EVENT) {
    return FALSE;
  }
  if (interrupts.fetch_add(1) > 0) {
    std::_Exit(interrupted_exit_code);
  }
  return TRUE;
}

// One write of at most INT_MAX bytes (what _write takes).
long write_some(int fd, std::string_view bytes) noexcept {
  const auto chunk =
      static_cast<unsigned int>(bytes.size() < static_cast<std::size_t>(INT_MAX)
                                    ? bytes.size()
                                    : static_cast<std::size_t>(INT_MAX));
  return _write(fd, bytes.data(), chunk);
}

#else

void on_sigint(int /*signal*/) {
  if (interrupts.fetch_add(1) > 0) {
    std::_Exit(interrupted_exit_code);
  }
}

long write_some(int fd, std::string_view bytes) noexcept {
  return ::write(fd, bytes.data(), bytes.size());
}

#endif

}  // namespace

void install_handlers() {
#if defined(_WIN32)
  SetConsoleCtrlHandler(on_console_event, TRUE);
  static_cast<void>(_setmode(1, _O_BINARY));
#else
  struct sigaction action{};
  action.sa_handler = on_sigint;
  sigemptyset(&action.sa_mask);
  // Interrupted reads and writes restart; the flag is polled, not awaited.
  action.sa_flags = SA_RESTART;
  sigaction(SIGINT, &action, nullptr);
  struct sigaction ignore{};
  ignore.sa_handler = SIG_IGN;
  sigemptyset(&ignore.sa_mask);
  sigaction(SIGPIPE, &ignore, nullptr);
#endif
}

bool interrupt_requested() noexcept { return interrupts.load() > 0; }

std::expected<void, std::error_code> write_all(
    int fd, std::string_view bytes) noexcept {
  while (not bytes.empty()) {
    const long written = write_some(fd, bytes);
    if (written < 0) {
      if (errno == EINTR) {
        continue;
      }
      return std::unexpected{std::error_code{errno, std::generic_category()}};
    }
    bytes.remove_prefix(static_cast<std::size_t>(written));
  }
  return {};
}

std::expected<void, std::error_code> write_stdout(
    std::string_view bytes) noexcept {
  return write_all(1, bytes);
}

void write_stderr(std::string_view bytes) noexcept {
  // A failure has nowhere left to be reported.
  const auto ignored = write_all(2, bytes);
  static_cast<void>(ignored);
}

bool is_broken_pipe(std::error_code ec) noexcept {
  return ec == std::errc::broken_pipe;
}

}  // namespace mov::cli::terminal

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
#include <stdlib.h>  // NOLINT(modernize-deprecated-headers): _doserrno
#include <windows.h>

#include <climits>
#else
#include <fcntl.h>
#include <unistd.h>

#include <array>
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

std::error_code from_errno() noexcept {
  return std::error_code{errno, std::generic_category()};
}

#if defined(_WIN32)

// The event the handler sets, or null. A handle, never closed: see
// open_interrupt_event.
std::atomic<HANDLE> wake_event{nullptr};

BOOL WINAPI on_console_event(DWORD event) {
  if (event != CTRL_C_EVENT and event != CTRL_BREAK_EVENT) {
    return FALSE;
  }
  if (interrupts.fetch_add(1) > 0) {
    // The handler runs on a thread of its own: end the whole process now,
    // without the exit handlers the main thread may be in the middle of.
    TerminateProcess(GetCurrentProcess(), interrupted_exit_code);
  }
  if (const HANDLE wake = wake_event.load(); wake != nullptr) {
    static_cast<void>(SetEvent(wake));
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

// Why the last write failed. A pipe whose reader has gone is ERROR_NO_DATA
// (the reader closed its end) or ERROR_BROKEN_PIPE; the CRT does not map
// the first to EPIPE everywhere, so both are told apart here.
std::error_code write_error() noexcept {
  const unsigned long os_error = _doserrno;
  if (os_error == ERROR_NO_DATA or os_error == ERROR_BROKEN_PIPE) {
    return std::make_error_code(std::errc::broken_pipe);
  }
  return from_errno();
}

#else

// The write end of the self-pipe, or -1. A signal handler may touch only
// lock-free atomics.
std::atomic<int> wake_fd{-1};

void on_sigint(int /*signal*/) {
  if (interrupts.fetch_add(1) > 0) {
    std::_Exit(interrupted_exit_code);
  }
  if (const int fd = wake_fd.load(); fd >= 0) {
    // A full pipe already holds a wake-up: the result does not matter.
    const int saved = errno;
    const char byte = 1;
    [[maybe_unused]] const auto written = ::write(fd, &byte, 1);
    errno = saved;
  }
}

bool set_flags(int fd) noexcept {
  // NOLINTBEGIN(cppcoreguidelines-pro-type-vararg): fcntl(2)
  const int status = ::fcntl(fd, F_GETFL);
  const int descriptor = ::fcntl(fd, F_GETFD);
  return status >= 0 and descriptor >= 0 and
         ::fcntl(fd, F_SETFL, status | O_NONBLOCK) == 0 and
         ::fcntl(fd, F_SETFD, descriptor | FD_CLOEXEC) == 0;
  // NOLINTEND(cppcoreguidelines-pro-type-vararg)
}

long write_some(int fd, std::string_view bytes) noexcept {
  return ::write(fd, bytes.data(), bytes.size());
}

std::error_code write_error() noexcept { return from_errno(); }

#endif

}  // namespace

std::expected<void, std::error_code> install_handlers() {
#if defined(_WIN32)
  if (SetConsoleCtrlHandler(on_console_event, TRUE) == 0) {
    return std::unexpected{std::error_code{static_cast<int>(GetLastError()),
                                           std::system_category()}};
  }
  if (_setmode(1, _O_BINARY) == -1) {
    return std::unexpected{from_errno()};
  }
#else
  struct sigaction previous{};
  if (sigaction(SIGINT, nullptr, &previous) != 0) {
    return std::unexpected{from_errno()};
  }
  // A shell starts a background job with SIGINT ignored; it stays ignored.
  if (previous.sa_handler != SIG_IGN) {
    struct sigaction action{};
    action.sa_handler = on_sigint;
    sigemptyset(&action.sa_mask);
    // Interrupted reads and writes restart; the flag is polled, not awaited.
    action.sa_flags = SA_RESTART;
    if (sigaction(SIGINT, &action, nullptr) != 0) {
      return std::unexpected{from_errno()};
    }
  }
  struct sigaction ignore{};
  ignore.sa_handler = SIG_IGN;
  sigemptyset(&ignore.sa_mask);
  if (sigaction(SIGPIPE, &ignore, nullptr) != 0) {
    return std::unexpected{from_errno()};
  }
#endif
  return {};
}

bool interrupt_requested() noexcept { return interrupts.load() > 0; }

#if defined(_WIN32)

std::expected<void*, std::error_code> open_interrupt_event() {
  // Auto-reset: one wait consumes one wake-up, as a drained pipe does.
  const HANDLE event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
  if (event == nullptr) {
    return std::unexpected{std::error_code{static_cast<int>(GetLastError()),
                                           std::system_category()}};
  }
  wake_event.store(event);
  return event;
}

#else

std::expected<int, std::error_code> open_interrupt_pipe() {
  std::array<int, 2> ends{-1, -1};
  if (::pipe(ends.data()) != 0) {
    return std::unexpected{from_errno()};
  }
  if (not set_flags(ends[0]) or not set_flags(ends[1])) {
    const std::error_code ec = from_errno();
    static_cast<void>(::close(ends[0]));
    static_cast<void>(::close(ends[1]));
    return std::unexpected{ec};
  }
  wake_fd.store(ends[1]);
  return ends[0];
}

void drain_interrupt_pipe(int fd) noexcept {
  std::array<char, 64> sink{};
  while (::read(fd, sink.data(), sink.size()) > 0) {
  }
}

#endif

std::expected<void, std::error_code> write_all(
    int fd, std::string_view bytes) noexcept {
  while (not bytes.empty()) {
    const long written = write_some(fd, bytes);
    if (written < 0) {
      if (errno == EINTR) {
        continue;
      }
      return std::unexpected{write_error()};
    }
    if (written == 0) {
      // No progress and no error: retrying could spin forever.
      return std::unexpected{std::make_error_code(std::errc::io_error)};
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

void keep_standard_descriptors_open() noexcept {
#if !defined(_WIN32)
  for (int fd = 0; fd <= 2; ++fd) {
    if (fcntl(fd, F_GETFD) == -1 and errno == EBADF) {
      // The lowest free descriptor is `fd` itself: the ones below are open.
      static_cast<void>(open("/dev/null", O_RDWR));
    }
  }
#endif
}

bool is_terminal(int fd) noexcept {
  // The CRT's invalid-parameter handler ends the process on a negative
  // descriptor (_isatty); isatty just fails with EBADF.
  if (fd < 0) {
    return false;
  }
#if defined(_WIN32)
  return _isatty(fd) != 0;
#else
  return isatty(fd) != 0;
#endif
}

bool stderr_is_terminal() noexcept {
#if defined(_WIN32)
  // _isatty is true for NUL too; only a console has a console mode.
  DWORD mode = 0;
  return GetConsoleMode(GetStdHandle(STD_ERROR_HANDLE), &mode) != 0;
#else
  return is_terminal(2);
#endif
}

bool is_broken_pipe(std::error_code ec) noexcept {
  return ec == std::errc::broken_pipe;
}

}  // namespace mov::cli::terminal

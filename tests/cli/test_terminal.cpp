// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The terminal (docs/providers-design.md section 9.2): writes that survive a
// closed pipe, and the interrupt handler. The handler is process-wide (and
// Catch2 has its own for SIGINT), so the POSIX cases run in a forked child;
// Windows has no fork and skips them.

#include <catch2/catch_test_macros.hpp>
#include <cerrno>
#include <cstddef>
#include <filesystem>
#include <string>
#include <system_error>

#include "mov/cli/terminal.hpp"
#include "mov/test/scratch_dir.hpp"

#if !defined(_WIN32)
#include <fcntl.h>
#include <sys/wait.h>
#include <unistd.h>

#include <csignal>
#endif

namespace terminal = mov::cli::terminal;

#if !defined(_WIN32)
namespace {

/// Runs `child` in a forked process, which exits with its return value, and
/// returns how the child ended: its exit code, or 1000 + the signal that
/// killed it.
template <class F>
int in_child(F child) {
  const pid_t pid = fork();
  REQUIRE(pid >= 0);
  if (pid == 0) {
    _exit(child());
  }
  int status = 0;
  REQUIRE(waitpid(pid, &status, 0) == pid);
  if (WIFSIGNALED(status)) {
    return 1000 + WTERMSIG(status);
  }
  return WEXITSTATUS(status);
}

}  // namespace

TEST_CASE("terminal: a write to a closed pipe is EPIPE, not SIGPIPE",
          "[cli][terminal]") {
  const int ended = in_child([] {
    if (not terminal::install_handlers()) {
      return 9;
    }
    int fds[2];  // NOLINT(modernize-avoid-c-arrays): pipe()'s interface
    if (pipe(fds) != 0) {
      return 10;
    }
    close(fds[0]);
    const auto written = terminal::write_all(fds[1], "no reader");
    if (written) {
      return 11;
    }
    return terminal::is_broken_pipe(written.error()) ? 0 : 12;
  });
  CHECK(ended == 0);
}

TEST_CASE("terminal: the first SIGINT sets the flag, the second exits 130",
          "[cli][terminal]") {
  const int ended = in_child([] {
    if (not terminal::install_handlers()) {
      return 9;
    }
    if (terminal::interrupt_requested()) {
      return 20;
    }
    raise(SIGINT);
    if (not terminal::interrupt_requested()) {
      return 21;
    }
    raise(SIGINT);
    return 22;  // not reached: the handler ended the process
  });
  CHECK(ended == 130);
}

TEST_CASE("terminal: the SIGINT handler wakes the self-pipe",
          "[cli][terminal]") {
  const int ended = in_child([] {
    if (not terminal::install_handlers()) {
      return 9;
    }
    const auto fd = terminal::open_interrupt_pipe();
    if (not fd) {
      return 30;
    }
    char byte = 0;
    if (read(*fd, &byte, 1) != -1 or errno != EAGAIN) {
      return 31;  // empty and non-blocking before the interrupt
    }
    raise(SIGINT);
    if (read(*fd, &byte, 1) != 1) {
      return 32;
    }
    terminal::drain_interrupt_pipe(*fd);
    return terminal::interrupt_requested() ? 0 : 33;
  });
  CHECK(ended == 0);
}

TEST_CASE("terminal: a SIGINT ignored at start stays ignored",
          "[cli][terminal]") {
  // What a shell does to a background job: the job must not take Ctrl-C
  // meant for the foreground.
  const int ended = in_child([] {
    signal(SIGINT, SIG_IGN);
    if (not terminal::install_handlers()) {
      return 9;
    }
    raise(SIGINT);
    raise(SIGINT);
    return terminal::interrupt_requested() ? 40 : 0;
  });
  CHECK(ended == 0);
}

TEST_CASE("terminal: without the handlers SIGINT kills", "[cli][terminal]") {
  // The control case: the child above survived its first SIGINT because of
  // the handler, not by accident.
  const int ended = in_child([] {
    signal(SIGINT, SIG_DFL);
    raise(SIGINT);
    return 30;
  });
  CHECK(ended == 1000 + SIGINT);
}

TEST_CASE("terminal: write_all writes everything to a file",
          "[cli][terminal]") {
  const mov::test::ScratchDir dir;
  const std::string path = (dir / "out.bin").string();
  const int fd = open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
  REQUIRE(fd >= 0);
  const std::string bytes(std::size_t{3} << 20, 'x');
  CHECK(terminal::write_all(fd, bytes).has_value());
  close(fd);
  CHECK(mov::test::read_bytes(dir / "out.bin") == bytes);
}

TEST_CASE("terminal: a closed standard error is reopened, not reused",
          "[cli][terminal]") {
  const int ended = in_child([] {
    close(2);
    terminal::keep_standard_descriptors_open();
    // Descriptor 2 is open again (on /dev/null), so a file opened next
    // is not "standard error".
    if (fcntl(2, F_GETFD) == -1) {
      return 50;
    }
    const int next = open("/dev/null", O_RDONLY);
    return next > 2 ? 0 : 51;
  });
  CHECK(ended == 0);
}

TEST_CASE("terminal: a file is not a terminal", "[cli][terminal]") {
  const mov::test::ScratchDir dir;
  const std::string path = (dir / "plain.bin").string();
  const int fd = open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
  REQUIRE(fd >= 0);
  CHECK_FALSE(terminal::is_terminal(fd));
  close(fd);
}

// (MSVC's CRT treats a bad descriptor as an invalid parameter and aborts.)
TEST_CASE("terminal: a bad descriptor is an error", "[cli][terminal]") {
  const auto written = terminal::write_all(-1, "x");
  REQUIRE(not written.has_value());
  CHECK(written.error() == std::errc::bad_file_descriptor);
  CHECK(not terminal::is_broken_pipe(written.error()));
}
#endif

TEST_CASE("terminal: EPIPE is a closed pipe, other errors are not",
          "[cli][terminal]") {
  CHECK(terminal::is_broken_pipe(std::make_error_code(std::errc::broken_pipe)));
  CHECK(not terminal::is_broken_pipe(
      std::make_error_code(std::errc::no_space_on_device)));
  CHECK(not terminal::is_broken_pipe(std::error_code{}));
}

TEST_CASE("terminal: a negative descriptor is not a terminal",
          "[cli][terminal]") {
  // (MSVC's _isatty would abort on it: is_terminal checks first.)
  CHECK_FALSE(terminal::is_terminal(-1));
}

// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The process's terminal: the interrupt handler and the standard streams
// (docs/providers-design.md section 9.2). POSIX and Windows behind one
// interface; main() and the tests are the only callers.

#pragma once

#include <expected>
#include <string_view>
#include <system_error>

namespace mov::cli::terminal {

/// POSIX: opens /dev/null on each of descriptors 0, 1 and 2 that is closed
/// (`prog 2>&-`), so that the first file the program opens does not become
/// "standard error" and receive a progress line or a diagnostic. Call it
/// first thing in main. Windows: does nothing.
void keep_standard_descriptors_open() noexcept;

/// Installs the interrupt handling of the process, once, before anything
/// else runs:
///  - POSIX: SIGINT's handler only counts the signal (a lock-free atomic);
///    the second SIGINT ends the process at once with `_Exit(130)`. A SIGINT
///    that was ignored when the process started (a background job) stays
///    ignored. SIGPIPE is ignored, so a write to a closed pipe fails with
///    EPIPE instead of killing the process.
///  - Windows: a console control handler (the system runs it on a thread of
///    its own) does the same for Ctrl-C and Ctrl-Break, the second ending the
///    process with TerminateProcess(130); standard output is switched to
///    binary, so CSV keeps its CRLF and IMEDS its LF.
/// The work polls interrupt_requested() (io's readers through their stop
/// token); a run that has not committed its output ends with 130 because the
/// flag is set. The error is the system call that failed; the process can
/// still run, with the default handling.
[[nodiscard]] std::expected<void, std::error_code> install_handlers();

/// Whether an interrupt arrived since install_handlers.
[[nodiscard]] bool interrupt_requested() noexcept;

#if defined(_WIN32)
/// An auto-reset event for an event loop (a QWinEventNotifier on it): from
/// now on the console handler, after counting the interrupt, sets it
/// (SetEvent is all the handler's thread does). Created once; it lives as
/// long as the process and is never closed, so a handler running while the
/// process ends never sets a closed handle. Returns the event's HANDLE.
/// Call it once, after install_handlers.
[[nodiscard]] std::expected<void*, std::error_code> open_interrupt_event();
#else
/// A self-pipe for an event loop (a QSocketNotifier on the read end): from
/// now on the SIGINT handler, after counting the interrupt, writes one byte
/// to it (write(2) is async-signal-safe). Both ends are non-blocking and
/// close-on-exec. Returns the read end; the pipe lives as long as the
/// process. Call it once, after install_handlers.
[[nodiscard]] std::expected<int, std::error_code> open_interrupt_pipe();

/// Reads and discards what the pipe's read end `fd` holds.
void drain_interrupt_pipe(int fd) noexcept;
#endif

/// Writes all of `bytes` to the file descriptor `fd`, retrying short writes
/// and EINTR. The error is the C library's (std::generic_category); a pipe
/// whose reader has gone is std::errc::broken_pipe on every platform, and a
/// write that makes no progress is std::errc::io_error.
[[nodiscard]] std::expected<void, std::error_code> write_all(
    int fd, std::string_view bytes) noexcept;

/// write_all to standard output (descriptor 1).
[[nodiscard]] std::expected<void, std::error_code> write_stdout(
    std::string_view bytes) noexcept;

/// write_all to standard error (descriptor 2), errors ignored.
void write_stderr(std::string_view bytes) noexcept;

/// Whether descriptor `fd` is a terminal (isatty): false for a negative
/// descriptor and for one that is not open.
[[nodiscard]] bool is_terminal(int fd) noexcept;

/// Whether standard error is a terminal: where `fetch --progress=auto`
/// decides. Windows asks for a console (GetConsoleMode), so NUL is not one.
[[nodiscard]] bool stderr_is_terminal() noexcept;

/// The reader of the pipe went away (EPIPE): the end of the output is not
/// wanted, which is not a failure of the run.
[[nodiscard]] bool is_broken_pipe(std::error_code ec) noexcept;

}  // namespace mov::cli::terminal

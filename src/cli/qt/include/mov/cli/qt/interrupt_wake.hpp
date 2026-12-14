// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// SIGINT on the event loop (docs/providers-design.md section 9.2): the
// terminal's handler only counts the interrupt and wakes the loop, which
// then calls `on_interrupt` on the thread the wake lives on. POSIX: a
// self-pipe watched by a QSocketNotifier; Windows: an event the console
// handler sets, watched by a QWinEventNotifier.

#pragma once

#include <QObject>
#include <expected>
#include <functional>
#include <memory>
#include <system_error>

#if defined(_WIN32)
#include <QWinEventNotifier>
#else
#include <QSocketNotifier>
#endif

namespace mov::cli::qt {

class InterruptWake final : public QObject {
 public:
  /// Installs the wake-up (after terminal::install_handlers). The error is
  /// the system call that failed: the run still polls the flag, but a
  /// network command then waits for its exchanges to end on their own.
  [[nodiscard]] static std::expected<std::unique_ptr<InterruptWake>,
                                     std::error_code>
  make(std::function<void()> on_interrupt, QObject* parent = nullptr);

  InterruptWake(const InterruptWake&) = delete;
  InterruptWake& operator=(const InterruptWake&) = delete;
  InterruptWake(InterruptWake&&) = delete;
  InterruptWake& operator=(InterruptWake&&) = delete;
  ~InterruptWake() override;

  /// What the wake-up calls (tests call it directly).
  void fire();

 private:
  InterruptWake(std::function<void()> on_interrupt, QObject* parent);

  std::function<void()> on_interrupt_;
#if defined(_WIN32)
  std::unique_ptr<QWinEventNotifier> notifier_;
#else
  int fd_{-1};
  std::unique_ptr<QSocketNotifier> notifier_;
#endif
};

}  // namespace mov::cli::qt

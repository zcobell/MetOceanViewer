// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/cli/qt/interrupt_wake.hpp"

#include <QObject>
#include <expected>
#include <functional>
#include <memory>
#include <system_error>
#include <utility>

#include "mov/cli/terminal.hpp"

#if defined(_WIN32)
#include <QWinEventNotifier>
#else
#include <QSocketNotifier>
#endif

namespace mov::cli::qt {

InterruptWake::InterruptWake(std::function<void()> on_interrupt,
                             QObject* parent)
    : QObject{parent}, on_interrupt_{std::move(on_interrupt)} {}

std::expected<std::unique_ptr<InterruptWake>, std::error_code>
InterruptWake::make(std::function<void()> on_interrupt, QObject* parent) {
  // The constructor is private: make_unique cannot call it.
  std::unique_ptr<InterruptWake> wake{
      new InterruptWake{std::move(on_interrupt), parent}};
#if defined(_WIN32)
  // Not built by any check yet (Qt is off in dev-msvc-xwin): the same shape
  // as the pipe below, with the console handler's thread touching no Qt
  // object, only the event.
  const auto event = terminal::open_interrupt_event();
  if (not event) {
    return std::unexpected{event.error()};
  }
  wake->notifier_ = std::make_unique<QWinEventNotifier>(*event);
  QObject::connect(wake->notifier_.get(), &QWinEventNotifier::activated,
                   wake.get(), [w = wake.get()] { w->fire(); });
#else
  const auto fd = terminal::open_interrupt_pipe();
  if (not fd) {
    return std::unexpected{fd.error()};
  }
  wake->fd_ = *fd;
  wake->notifier_ =
      std::make_unique<QSocketNotifier>(*fd, QSocketNotifier::Read);
  QObject::connect(wake->notifier_.get(), &QSocketNotifier::activated,
                   wake.get(), [w = wake.get()] {
                     terminal::drain_interrupt_pipe(w->fd_);
                     w->fire();
                   });
#endif
  return wake;
}

InterruptWake::~InterruptWake() = default;

void InterruptWake::fire() {
  if (on_interrupt_) {
    on_interrupt_();
  }
}

}  // namespace mov::cli::qt

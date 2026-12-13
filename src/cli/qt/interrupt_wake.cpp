// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/cli/qt/interrupt_wake.hpp"

#include <QCoreApplication>
#include <QMetaObject>
#include <QObject>
#include <expected>
#include <functional>
#include <memory>
#include <system_error>
#include <utility>

#include "mov/cli/terminal.hpp"

#if !defined(_WIN32)
#include <QSocketNotifier>
#endif

namespace mov::cli::qt {

namespace {

#if defined(_WIN32)
// The wake in use. Set and cleared on the main thread, and read there: the
// console handler's thread never touches the object.
InterruptWake* live_wake =
    nullptr;  // NOLINT(cppcoreguidelines-avoid-non-const-global-variables)

// The console handler's thread: queue a call to the application object,
// which outlives every wake; it finds the wake on the main thread.
void queue_fire(void* /*context*/) noexcept {
  QMetaObject::invokeMethod(
      QCoreApplication::instance(),
      [] {
        if (live_wake != nullptr) {
          live_wake->fire();
        }
      },
      Qt::QueuedConnection);
}
#endif

}  // namespace

InterruptWake::InterruptWake(std::function<void()> on_interrupt,
                             QObject* parent)
    : QObject{parent}, on_interrupt_{std::move(on_interrupt)} {}

std::expected<std::unique_ptr<InterruptWake>, std::error_code>
InterruptWake::make(std::function<void()> on_interrupt, QObject* parent) {
  // The constructor is private: make_unique cannot call it.
  std::unique_ptr<InterruptWake> wake{
      new InterruptWake{std::move(on_interrupt), parent}};
#if defined(_WIN32)
  live_wake = wake.get();
  terminal::set_interrupt_callback(queue_fire, nullptr);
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

InterruptWake::~InterruptWake() {
#if defined(_WIN32)
  terminal::set_interrupt_callback(nullptr, nullptr);
  live_wake = nullptr;
#endif
}

void InterruptWake::fire() {
  if (on_interrupt_) {
    on_interrupt_();
  }
}

}  // namespace mov::cli::qt

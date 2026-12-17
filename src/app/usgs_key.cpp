// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/usgs_key.hpp"

#include <QFuture>
#include <QObject>
#include <QPromise>
#include <chrono>
#include <expected>
#include <memory>
#include <optional>
#include <utility>
#include <variant>

#include "mov/app/secret_store.hpp"
#include "mov/app/timer.hpp"
#include "mov/providers/api_key.hpp"

namespace mov::app {

namespace {

UsgsKeyOutcome outcome_of(std::expected<SecretRead, SecretError> read) {
  if (not read) {
    return UsgsKeyFailed{.error = std::move(read).error()};
  }
  if (not read->secret) {
    return UsgsKeyAbsent{.storage = read->storage};
  }
  auto key = providers::ApiKey::make(read->secret->reveal());
  if (not key) {
    return UsgsKeyUnusable{.error = key.error(), .storage = read->storage};
  }
  return UsgsKeyFound{.key = *std::move(key), .storage = read->storage};
}

// One load, a child of the caller's context: destroying the context
// destroys it, its timer and its promise (whose future then finishes
// cancelled), and drops the read's continuation, whose context it is.
class UsgsKeyLoad final : public QObject {
 public:
  UsgsKeyLoad(TimerSource& timers, QObject& context)
      : QObject{&context},
        timer_{timers.make_timer([this] { settle(UsgsKeyTimedOut{}); })} {
    promise_.start();
  }
  UsgsKeyLoad(const UsgsKeyLoad&) = delete;
  UsgsKeyLoad& operator=(const UsgsKeyLoad&) = delete;
  UsgsKeyLoad(UsgsKeyLoad&&) = delete;
  UsgsKeyLoad& operator=(UsgsKeyLoad&&) = delete;
  ~UsgsKeyLoad() override = default;

  [[nodiscard]] QFuture<UsgsKeyOutcome> future() { return promise_.future(); }
  void arm(std::chrono::milliseconds bound) { timer_->start(bound); }

  /// The first answer wins; the load then goes.
  void settle(UsgsKeyOutcome outcome) {
    if (settled_) {
      return;
    }
    settled_ = true;
    timer_->stop();
    promise_.addResult(std::move(outcome));
    promise_.finish();
    deleteLater();
  }

 private:
  QPromise<UsgsKeyOutcome> promise_;
  std::unique_ptr<Timer> timer_;
  bool settled_ = false;
};

}  // namespace

std::optional<providers::ApiKey> usgs_key_of(const UsgsKeyOutcome& outcome) {
  if (const auto* found = std::get_if<UsgsKeyFound>(&outcome)) {
    return found->key;
  }
  return std::nullopt;
}

QFuture<UsgsKeyOutcome> load_usgs_key(const SecretStore& store,
                                      TimerSource& timers, QObject& context,
                                      std::chrono::milliseconds bound) {
  // Owned by `context` (its parent) until it settles.
  auto* load = new UsgsKeyLoad{timers, context};
  QFuture<UsgsKeyOutcome> future = load->future();
  load->arm(bound);
  store.read(SecretName::usgs_api_key)
      .then(load, [load](std::expected<SecretRead, SecretError> read) {
        load->settle(outcome_of(std::move(read)));
      });
  return future;
}

}  // namespace mov::app

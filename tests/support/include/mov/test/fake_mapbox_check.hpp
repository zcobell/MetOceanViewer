// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QMetaObject>
#include <QObject>
#include <cstddef>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "mov/app/mapbox_token.hpp"
#include "mov/app/mapbox_token_check.hpp"

namespace mov::test {

/// A MapboxTokenCheck that answers when told: each check() is held, with
/// the token it was given, until answer() answers the oldest. With
/// `answer_by_itself`, each check is answered with it from the event loop,
/// as a real check is. cancel() drops every check held.
class FakeMapboxCheck final : public mov::app::MapboxTokenCheck {
 public:
  explicit FakeMapboxCheck(
      std::optional<mov::app::MapboxVerdict> answer_by_itself = std::nullopt)
      : answer_by_itself_{answer_by_itself} {}

  void check(const mov::app::MapboxToken& token, Done done) override {
    asked.emplace_back(token.reveal());
    pending_.push_back(std::move(done));
    if (answer_by_itself_) {
      QMetaObject::invokeMethod(
          &context_, [this] { answer(*answer_by_itself_); },
          Qt::QueuedConnection);
    }
  }
  void cancel() noexcept override {
    pending_.clear();
    ++cancels;
  }
  /// Answers the oldest check() held with `verdict`; false if none is.
  bool answer(mov::app::MapboxVerdict verdict) {
    if (pending_.empty()) {
      return false;
    }
    const Done done = std::move(pending_.front());
    pending_.erase(pending_.begin());
    done(verdict);
    return true;
  }
  [[nodiscard]] std::size_t waiting() const noexcept { return pending_.size(); }

  /// The tokens asked about, in order.
  std::vector<std::string> asked;
  /// cancel()'s calls.
  int cancels = 0;

 private:
  std::optional<mov::app::MapboxVerdict> answer_by_itself_;
  std::vector<Done> pending_;
  /// The queued answers' context: none runs once this is gone.
  QObject context_;
};

}  // namespace mov::test

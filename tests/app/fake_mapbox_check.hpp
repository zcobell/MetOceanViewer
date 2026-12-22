// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <string>
#include <utility>
#include <vector>

#include "mov/app/mapbox_token.hpp"
#include "mov/app/mapbox_token_check.hpp"

namespace mov::test {

/// A MapboxTokenCheck that answers when told: each check() is held, with
/// the token it was given, until answer() answers the oldest.
class FakeMapboxCheck final : public mov::app::MapboxTokenCheck {
 public:
  void check(const mov::app::MapboxToken& token, Done done) override {
    asked.emplace_back(token.reveal());
    pending_.push_back(std::move(done));
  }
  /// Answers the oldest check() held with `verdict`; false if none is.
  bool answer(mov::app::MapboxVerdict verdict) {
    if (pending_.empty()) {
      return false;
    }
    Done done = std::move(pending_.front());
    pending_.erase(pending_.begin());
    done(verdict);
    return true;
  }
  [[nodiscard]] std::size_t waiting() const noexcept { return pending_.size(); }

  /// The tokens asked about, in order.
  std::vector<std::string> asked;

 private:
  std::vector<Done> pending_;
};

}  // namespace mov::test

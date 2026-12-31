// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <expected>
#include <optional>
#include <utility>
#include <vector>

#include "mov/app/tile_cache_clearer.hpp"

namespace mov::test {

/// A TileCacheClearer that answers when told: each clear() is held, with
/// the cache it was given, until finish() answers the oldest.
class FakeTileCacheClearer final : public mov::app::TileCacheClearer {
 public:
  void clear(const mov::app::TileCacheLocation& cache, Done done) override {
    asked.push_back(cache);
    pending_.push_back(std::move(done));
  }
  /// Answers the oldest clear() held with `outcome`; false if none is.
  bool finish(
      std::expected<void, mov::app::TileCacheClearFailure> outcome = {}) {
    if (pending_.empty()) {
      return false;
    }
    const Done done = std::move(pending_.front());
    pending_.erase(pending_.begin());
    done(std::move(outcome));
    return true;
  }

  std::vector<mov::app::TileCacheLocation> asked;

 private:
  std::vector<Done> pending_;
};

}  // namespace mov::test

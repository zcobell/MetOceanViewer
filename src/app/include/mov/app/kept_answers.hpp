// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <cstddef>
#include <map>
#include <optional>
#include <vector>

#include "mov/app/all_stations_plan.hpp"
#include "mov/app/data_state.hpp"
#include "mov/app/pair_question.hpp"
#include "mov/view/pairing.hpp"

namespace mov::app {

/// What a gauge said to a question: its series, or nullopt for none.
struct GaugeAnswer {
  PairQuestion question;
  std::optional<FetchedArrival> arrival;
};

/// The answers of the gauges of a run, so that a shorter time, or a run that
/// was shifted, asks nothing again. Their memory is bounded: an answer that
/// would go beyond it is not kept, and is asked for again when it is needed.
/// The first to come stay, and not the last, since all are wanted in turn.
///
/// What it drops is freed on the pool.
class KeptAnswers {
 public:
  /// Some 240 MB, at the 24 bytes of a sample and its time: a year of one
  /// gauge at six minutes is 2 MB, ten days are 60 kB.
  static constexpr std::size_t most_samples = 10'000'000;

  explicit KeptAnswers(std::size_t most = most_samples) : most_{most} {}
  KeptAnswers(const KeptAnswers&) = delete;
  KeptAnswers& operator=(const KeptAnswers&) = delete;
  KeptAnswers(KeptAnswers&&) = delete;
  KeptAnswers& operator=(KeptAnswers&&) = delete;
  ~KeptAnswers();

  /// The answer that covers the time of `question`; null without one. Good
  /// until the next call that is not const.
  [[nodiscard]] const GaugeAnswer* find(const PairQuestion& question) const;
  /// Keeps `answer` in place of those that it covers, if there is room.
  void keep(GaugeAnswer answer);
  /// Drops what `plan` does not ask for, over whatever time.
  void keep_only_for(const AllStationsPlan& plan);
  void clear();

  /// The samples of all that is kept. What the open session has is counted
  /// with it, and not here.
  [[nodiscard]] std::size_t samples() const noexcept { return samples_; }

 private:
  /// Drops those for which `is_needless` holds.
  template <class IsNeedless>
  void drop_if(std::vector<GaugeAnswer>& of_gauge, IsNeedless is_needless);

  std::size_t most_;
  std::size_t samples_ = 0;
  std::map<view::SeriesOfGauge, std::vector<GaugeAnswer>> answers_;
};

}  // namespace mov::app

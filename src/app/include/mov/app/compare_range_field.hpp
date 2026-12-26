// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QObject>
#include <QString>
#include <chrono>
#include <vector>

#include "mov/app/clock.hpp"
#include "mov/app/display_setting.hpp"
#include "mov/app/range_field.hpp"
#include "mov/core/time.hpp"
#include "mov/view/history_limit.hpp"
#include "mov/view/query_state.hpp"

namespace mov::app {

class CompareFetch;
class CompareSet;
class Query;

/// The Range field of Compare mode (docs/chart-design.md §7.3): the one range
/// of the set, CompareFetch's.
///
/// - Without members there is none to edit: the field is off, says why, and
///   shows the Query's range, which the first member brings.
/// - **A day is offered when at least one member can have data on it**: back to
///   the longest history among them, and past today when one's parameter has
///   predictions (decision 121). A member whose data end sooner says so in its
///   row. A file's station can have data on any day: with one, all are offered.
/// - "Fetch range" with the range that is there asks again for the members that
///   have no data (CompareFetch::set_range).
///
/// QML reads it as a RangeField.
class CompareRangeField final : public RangeField {
  Q_OBJECT

 public:
  /// Each reference must outlive the object.
  CompareRangeField(const CompareSet& set, CompareFetch& fetch,
                    const Query& query, const Clock& clock,
                    const DisplaySetting& display, QObject* parent = nullptr);
  CompareRangeField(const CompareRangeField&) = delete;
  CompareRangeField& operator=(const CompareRangeField&) = delete;
  CompareRangeField(CompareRangeField&&) = delete;
  CompareRangeField& operator=(CompareRangeField&&) = delete;
  ~CompareRangeField() override;

  [[nodiscard]] QString rangeNote() const override;
  [[nodiscard]] QString historyNote() const override;
  /// Whether the set's range goes on after today, where a member with `choice`
  /// has no data: it has no predictions.
  [[nodiscard]] bool cut_at_today(const view::StationChoice& choice) const;

 protected:
  [[nodiscard]] core::QueryRange asked_range() const override;
  [[nodiscard]] view::DayLimits day_limits(
      std::chrono::sys_days today) const override;
  void choose(const core::QueryRange& range) override;
  void fetch(const core::QueryRange& range) override;

 private:
  /// Whether a member is a file's station, whose data can be of any day.
  [[nodiscard]] bool has_file() const;
  /// What is asked of the members that a network serves.
  [[nodiscard]] std::vector<view::StationChoice> served() const;

  const CompareSet* set_;
  CompareFetch* fetch_;
  const Query* query_;
};

}  // namespace mov::app

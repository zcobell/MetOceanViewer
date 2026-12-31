// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QObject>
#include <QString>
#include <chrono>
#include <optional>
#include <vector>

#include "mov/app/clock.hpp"
#include "mov/app/display_setting.hpp"
#include "mov/app/range_field.hpp"
#include "mov/core/time.hpp"
#include "mov/view/history_limit.hpp"
#include "mov/view/query_state.hpp"

namespace mov::app {

class CompareData;
class CompareSet;
class Query;

/// The Range field of Compare mode (docs/chart-design.md §7.3): the one range
/// of the set, CompareData's.
///
/// - Without members there is none to edit: the field is off, says why, and
///   shows the Query's range, which the first member brings.
/// - **A day is offered when at least one member can have data on it**: back to
///   the longest history among them, and past today when one's parameter has
///   predictions (decision 121). A member whose data end sooner says so in its
///   row. A file's station can have data on any day: with one, all are offered.
/// - With files' stations only it is off too, and says why: it reads the time
///   that their data span (set_charted).
/// - Over a session's instants (CompareData::session_instants) it shows those,
///   and never now's.
/// - "Fetch range" with the range that is there asks again for the members that
///   have no data (CompareData::set_range).
///
/// QML reads it as a RangeField.
class CompareRangeField final : public RangeField {
  Q_OBJECT

 public:
  /// Each reference must outlive the object.
  CompareRangeField(const CompareSet& set, CompareData& data,
                    const Query& query, const Clock& clock,
                    const DisplaySetting& display, QObject* parent = nullptr);
  CompareRangeField(const CompareRangeField&) = delete;
  CompareRangeField& operator=(const CompareRangeField&) = delete;
  CompareRangeField(CompareRangeField&&) = delete;
  CompareRangeField& operator=(CompareRangeField&&) = delete;
  ~CompareRangeField() override;

  [[nodiscard]] QString rangeNote() const override;
  [[nodiscard]] QString historyNote() const override;

 protected:
  [[nodiscard]] bool of_files() const override;
  [[nodiscard]] core::QueryRange asked_range() const override;
  [[nodiscard]] std::optional<core::TimeRange> session_instants()
      const override;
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
  CompareData* data_;
  const Query* query_;
};

}  // namespace mov::app

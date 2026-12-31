// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QObject>
#include <QString>
#include <chrono>
#include <optional>
#include <variant>
#include <vector>

#include "mov/app/clock.hpp"
#include "mov/app/display_setting.hpp"
#include "mov/app/range_field.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/core/time.hpp"
#include "mov/view/history_limit.hpp"

namespace mov::test::app {

/// A range that keeps what was chosen for it: no station is asked for data.
class FakeRange final : public mov::app::RangeField {
 public:
  FakeRange(const mov::app::Clock& clock,
            const mov::app::DisplaySetting& display)
      : RangeField{clock, display, nullptr} {}

  std::vector<core::TimeRange> chosen;

  [[nodiscard]] QString rangeNote() const override { return {}; }
  [[nodiscard]] QString historyNote() const override {
    return QStringLiteral("Data begin in 1970");
  }

 protected:
  [[nodiscard]] bool of_files() const override { return false; }
  [[nodiscard]] core::QueryRange asked_range() const override {
    return core::Latest{.span = core::WindowSpan::of<1, std::chrono::days>()};
  }
  [[nodiscard]] view::DayLimits day_limits(
      std::chrono::sys_days today) const override {
    return {.earliest = std::chrono::sys_days{std::chrono::year{1970} / 1 / 1},
            .today = today,
            .horizon = view::Horizon::today};
  }
  void choose(const core::QueryRange& range) override { fetch(range); }
  void fetch(const core::QueryRange& range) override {
    if (const auto* const between = std::get_if<core::Between>(&range)) {
      chosen.push_back(between->range);
    }
  }
};

}  // namespace mov::test::app

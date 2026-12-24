// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/chart_content.hpp"

namespace mov::app {

std::expected<ChartContent, ZoneDoesNotCover> ChartContent::make(Fields f) {
  ChartContent c;
  c.series_ = std::move(f.series);
  c.span_ = f.requested;
  if (not c.span_) {
    c.span_ =
        *core::TimeRange::make(core::Time{}, core::Time{std::chrono::hours{1}});
  }
  return c;
}
std::optional<core::Time::duration> ChartContent::smallest_step() const {
  return {};
}

}  // namespace mov::app
namespace mov::app {
int swatch_of(const ChartColor&) { return 0; }
QString letter_of(const ChartColor&) { return {}; }
}  // namespace mov::app

// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/chart_words.hpp"

namespace mov::app {

namespace chart_words {
QString number(const QLocale&, double, view::LabelNotation) { return {}; }
QString quantity(const QLocale&, double, view::LabelNotation,
                 const std::optional<core::Unit>&) {
  return {};
}
QString tick(const QLocale&, const view::TimeTick&, const view::ZoneOffsets&) {
  return {};
}
QString moment(const QLocale&, core::Time, const view::ZoneOffsets&, Year) {
  return {};
}
QString window(const QLocale&, core::TimeRange, const view::ZoneOffsets&) {
  return {};
}
QString window_in_full(const QLocale&, core::TimeRange,
                       const view::ZoneOffsets&) {
  return {};
}
bool years_differ(core::TimeRange, const view::ZoneOffsets&) { return false; }
QString zone_names(core::TimeRange, const view::ZoneOffsets&) { return {}; }
QString description(const QLocale&, const ChartContent&,
                    const std::vector<bool>&, core::TimeRange) {
  return {};
}
QString from_utf8(std::string_view) { return {}; }
}  // namespace chart_words

}  // namespace mov::app

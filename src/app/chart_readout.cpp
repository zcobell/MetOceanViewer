// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/chart_readout.hpp"

namespace mov::app {

Readout make_readout(const ChartContent&, const std::vector<bool>&,
                     const Drawing*, const view::Cursor&, core::Time,
                     const QLocale&) {
  return {};
}
std::optional<std::size_t> primary_series(const ChartContent&,
                                          const std::vector<bool>&,
                                          core::TimeRange) {
  return {};
}

}  // namespace mov::app

// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/compare.hpp"

namespace mov::app {

Compare::Compare(CompareServices services)
    : stations_{services.stations},
      set_{services.query, stations_},
      data_{{.set = set_,
             .query = services.query,
             .display = services.display,
             .details = services.details,
             .projects = stations_.projects,
             .saved = services.saved},
            services.providers,
            services.clock,
            services.timers},
      undo_{set_, data_, stations_},
      feed_{{.set = set_,
             .data = data_,
             .display = services.display,
             .stations = stations_,
             .pairs = services.pairs},
            services.clock,
            services.chart_timers},
      panel_{{.set = set_,
              .data = data_,
              .undo = undo_,
              .feed = feed_,
              .selection = services.selection,
              .query = services.query,
              .display = services.display,
              .stations = stations_,
              .clock = services.clock}},
      announcer_{{.set = set_,
                  .data = data_,
                  .panel = panel_,
                  .stations = stations_,
                  .toasts = services.toasts}} {}

Compare::~Compare() = default;

ExportSource Compare::export_source() const {
  return compare_source({.set = set_, .data = data_, .feed = feed_}, stations_);
}

}  // namespace mov::app

// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/compare.hpp"

#include <QtCore/QtAssert>
#include <algorithm>
#include <optional>

#include "mov/app/compare_set.hpp"
#include "mov/core/time.hpp"
#include "mov/core/windows.hpp"
#include "mov/view/compare.hpp"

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

void Compare::forget() {
  announcer_.in_silence([this] {
    static_cast<void>(set_.clear());
    undo_.withdraw();
    feed_.set_measure(view::SeriesMeasure::observed);
  });
}

void Compare::restore(const RestoredCompare& session) {
  // Else put_back() would do nothing.
  Q_ASSERT(std::ranges::none_of(
      set_.members(), [](const auto& member) { return member.has_value(); }));
  announcer_.in_silence([&] {
    set_.put_back(session.members);
    // The members' fetches start on the next turn, over this range then.
    const auto resolved = session.at.and_then(
        [&](const core::TimeRange& at) -> std::optional<core::ResolvedRange> {
          const auto made = core::ResolvedRange::make(session.range, at);
          return made ? std::optional{*made} : std::nullopt;
        });
    if (resolved) {
      data_.restore_range(*resolved);
    } else {
      data_.set_range(session.range);
    }
    feed_.set_measure(session.measure);
    if (session.highlighted) {
      set_.highlight(set_.members()[session.highlighted->index()].transform(
          [](const Member& member) { return member.id; }));
    }
  });
}

ExportSource Compare::export_source() const {
  return compare_source({.set = set_, .data = data_, .feed = feed_}, stations_);
}

}  // namespace mov::app

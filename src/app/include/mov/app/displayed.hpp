// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QString>
#include <QTimeZone>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <utility>
#include <variant>
#include <vector>

#include "mov/app/chart_color.hpp"
#include "mov/app/chart_content.hpp"
#include "mov/app/project_layer.hpp"
#include "mov/app/selection_fetch.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/series_settings.hpp"
#include "mov/core/time.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/view/display.hpp"
#include "mov/view/ndbc_column_menu.hpp"
#include "mov/view/query_state.hpp"
#include "mov/view/saved_answer.hpp"
#include "mov/view/series_display.hpp"
#include "mov/view/station_ref.hpp"
#include "mov/view/station_settings.hpp"

namespace mov::app {

/// A time as a stat tile and a compared station's row say it, in `zone`: "Dec
/// 21, 20:54". As short as leaves no doubt which it is: with its year when that
/// is another than now's, "Sep 11, 2008, 19:00"; and as the chart's readout
/// says it (chart_words::moment) where clocks read it twice, "Nov 1, 01:30
/// CST".
[[nodiscard]] QString time_text(const QLocale& locale, core::Time at,
                                const QTimeZone& zone, core::Time now);

/// A stat tile as the panel shows it.
struct StatText {
  /// "Peak observed", ...
  QString label;
  /// The value in its unit, with the digits of its series: "1.25 m".
  QString value;
  /// When it was measured, in the display zone (time_text); empty for the mean.
  QString when;
  /// The series it is of, by its place in DisplayedSeries::series, and that
  /// one's color.
  std::size_t series = 0;
  ChartColor color;
  friend bool operator==(const StatText&, const StatText&) = default;
};

/// "Highest observed 2.31 m Sep 16, 08:30".
[[nodiscard]] QString in_a_line(const StatText& tile);

/// `tiles` of `series` as the panel shows them.
[[nodiscard]] std::vector<StatText> stat_texts(
    std::span<const view::StatTile> tiles,
    std::span<const view::ShownSeries> series, const QTimeZone& zone,
    core::Time now);

/// A display's text: the tiles, and what the chart's header and the footer
/// say.
struct DisplayText {
  /// DisplayedSeries::tiles, with times in the display zone.
  std::vector<StatText> tiles;
  /// The chart's title, the first series' quantity: "Water level".
  QString title;
  /// Its unit line: "m above MLLW".
  QString unit_line;
  /// The footer's count and interval: "721 values · 6-min interval".
  QString summary;
};

/// What a display is of besides its series: whose they are, what was asked
/// for, the zone its times are in and the time it is made.
struct DisplayContext {
  view::StationRef owner;
  /// The range that was fetched; nullopt for a project station.
  std::optional<core::TimeRange> requested;
  QTimeZone zone;
  core::Time now;
};

/// What the Details panel shows of a fetched station's series
/// (docs/gui-design.md §4.4): view::display_series' result, its text and its
/// chart, so that all three are of one derivation in one zone. Only worded
/// makes one, on the pool, so it always has its series. Shared read-only.
class Displayed {
 public:
  /// The series, their drawings and the tiles as values.
  [[nodiscard]] const view::DisplayedSeries& series() const& noexcept {
    return *series_;
  }
  [[nodiscard]] const view::DisplayedSeries& series() const&& = delete;
  /// The same, to share (never null): displays that differ in the zone only
  /// share one.
  [[nodiscard]] const std::shared_ptr<const view::DisplayedSeries>& shared()
      const& noexcept {
    return series_;
  }
  [[nodiscard]] const std::shared_ptr<const view::DisplayedSeries>& shared()
      const&& = delete;
  [[nodiscard]] const DisplayText& text() const& noexcept { return text_; }
  [[nodiscard]] const DisplayText& text() const&& = delete;
  /// The chart of the same series, which it shares: to copy it copies no
  /// sample.
  [[nodiscard]] const ChartContent& chart() const& noexcept { return chart_; }
  [[nodiscard]] const ChartContent& chart() const&& = delete;

 private:
  friend Displayed worded(std::shared_ptr<const view::DisplayedSeries> series,
                          const DisplayContext& context);
  Displayed(std::shared_ptr<const view::DisplayedSeries> series,
            DisplayText text, ChartContent chart) noexcept
      : series_{std::move(series)},
        text_{std::move(text)},
        chart_{std::move(chart)} {}

  std::shared_ptr<const view::DisplayedSeries> series_;
  DisplayText text_;
  ChartContent chart_;
};

/// A project station's series, in memory (docs/gui-design.md §4.7: a
/// project station's Details come from memory, with no fetch): the layer's
/// data, kept alive while shown, the station's position in it, and what the
/// user says of the layer's series. Other settings are other series, and those
/// of a run are not observed, so both are part of what a display is told by
/// (Derivation).
struct ProjectSeries {
  /// Never null.
  std::shared_ptr<const StationContent> layer;
  std::uint32_t station;
  /// They fit `layer`'s schema.
  core::SeriesSettings settings;
  view::LayerRole role;
  friend bool operator==(const ProjectSeries&, const ProjectSeries&) = default;
};

/// A network's answer: a fetch's, or one that a session kept
/// (docs/phase6-design.md §5). Never null, shared read-only.
using AnswerSource = std::variant<std::shared_ptr<const RawSeries>,
                                  std::shared_ptr<const view::SavedAnswer>>;

/// What Details displays: a network's answer, or a project station's series.
/// Cheap to copy.
using SeriesSource =
    std::variant<std::shared_ptr<const RawSeries>,
                 std::shared_ptr<const view::SavedAnswer>, ProjectSeries>;

/// Every series of `raw`, as a session keeps them: of an NDBC file every
/// column, whichever is shown.
[[nodiscard]] std::vector<view::SeriesInput> all_inputs(const RawSeries& raw);

/// How many samples `raw` holds, of all its series.
[[nodiscard]] std::size_t samples_in(const RawSeries& raw);

/// Whether `answer` has a value of `quantity`: a gauge that was out of order
/// sends its times without one.
[[nodiscard]] bool has_value_of(const AnswerSource& answer,
                                const core::QuantityId& quantity);

/// What a fetch's display depends on besides its series: the unit system
/// and zone, and the NDBC column chosen, which the query holds with the
/// station (view::NdbcChoice) since it starts anew with each one.
/// DisplaySetting::changed and Query::displayChanged signal their changes.
struct DisplayInputs {
  view::DisplayChoice choice;
  /// The NDBC column chosen; nullopt for the default column (and for the
  /// other providers).
  std::optional<view::NdbcColumn> column;
  friend bool operator==(const DisplayInputs&, const DisplayInputs&) = default;
};

/// The display inputs of `station` under the units and zone `choice`.
[[nodiscard]] DisplayInputs display_inputs(const view::DisplayChoice& choice,
                                           const view::StationChoice& station);

/// The part of DisplayInputs that the series depend on: all but the zone,
/// which only words them.
struct DerivationInputs {
  core::UnitSystem units;
  std::optional<view::NdbcColumn> column;
  friend bool operator==(const DerivationInputs&,
                         const DerivationInputs&) = default;
};

[[nodiscard]] DerivationInputs derivation_inputs(const DisplayInputs& inputs);

/// All that derive_series reads. A source compares by identity, and a project
/// station's by its settings too; both are immutable, so equal derivations
/// give equal series, which displays may share.
struct Derivation {
  /// Never a null answer.
  SeriesSource source;
  DerivationInputs inputs;
  friend bool operator==(const Derivation&, const Derivation&) = default;
};

/// Series at hand, and the derivation that gave them.
struct DerivedSeries {
  Derivation of;
  /// Never null.
  std::shared_ptr<const view::DisplayedSeries> series;
};

/// The series at hand are the display's: word them.
struct ShareSeries {
  /// Never null.
  std::shared_ptr<const view::DisplayedSeries> series;
};
/// Where a display gets its series: those at hand, or derived anew.
using SeriesFrom = std::variant<ShareSeries, Derivation>;

/// How to get `wanted`'s series, given those `held` (shown, or just landed),
/// if any, and the derivation whose series the display under way will have,
/// if one is. Nullopt when that one will have them: start nothing; when it
/// lands, it is worded in the zone of that moment. The one place that decides
/// that series are not derived twice.
[[nodiscard]] std::optional<SeriesFrom> series_plan(
    Derivation wanted, const std::optional<DerivedSeries>& held,
    const std::optional<Derivation>& under_way);

/// The series of `of`'s source in its unit system and, for NDBC, its column
/// (view::shown_column); never null. CPU work on the series, their drawings
/// (view::PlotSeries) included: run it on the pool (§3.4 rule 1). It may
/// throw only bad_alloc.
///
/// - CO-OPS: a series, an observed and predicted pair (with its residual),
///   the half of a pair that has data, or wind (speed, gust, direction).
///   A water level is the observed series, its prediction the predicted.
/// - USGS: the instantaneous series. A daily series shows nothing: the
///   Parameter field offers continuous series only (§4.7).
/// - NDBC: the shown column; nothing when the result lacks it.
/// - A saved answer: as the fetch that it was.
/// - A project station: each column of its table, a water level as observed
///   and its prediction as predicted (so a pair gets its residual), the
///   others as they are, and of a run all but a prediction as the run's;
///   each with its layer's settings (core::adjusted),
///   which its label names (layer_words::legend_note).
[[nodiscard]] std::shared_ptr<const view::DisplayedSeries> derive_series(
    const Derivation& of);

/// The display of `series` (never null), which it shares, in `context`. It
/// reads the tiles, the counts and each series' ends, not the samples, and
/// the platform's zone rules (zone_offsets), once: the chart's zone table
/// covers its whole span, so it lasts as long as the display. Run it on the
/// pool.
[[nodiscard]] Displayed worded(
    std::shared_ptr<const view::DisplayedSeries> series,
    const DisplayContext& context);

/// derive_series, then worded. Run it on the pool.
[[nodiscard]] Displayed derive_display(const Derivation& of,
                                       const DisplayContext& context);

}  // namespace mov::app

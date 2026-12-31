// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QString>
#include <QTimeZone>
#include <chrono>
#include <cstdint>
#include <expected>
#include <memory>
#include <optional>
#include <span>
#include <vector>

#include "mov/app/chart_color.hpp"
#include "mov/core/time.hpp"
#include "mov/view/axis_key.hpp"
#include "mov/view/line_style.hpp"
#include "mov/view/series_display.hpp"
#include "mov/view/station_ref.hpp"
#include "mov/view/zone_offsets.hpp"

/// What a chart shows, as a value (docs/chart-design.md §6.1): Details makes
/// one from the display it installs, the compare feed one from its members,
/// and Chart::set_content takes it. Nothing here copies a sample: the series
/// are shared.
namespace mov::app {

/// The first showing of data that a fetch has just brought: a view draws the
/// lines of a debut in from left to right, once (docs/chart-design.md §7.1,
/// decision 144). Later ones have a higher serial. Data that are shown again,
/// in other units or on another datum or as a refresh, keep theirs.
struct Debut {
  /// From 1.
  int serial;
  friend constexpr auto operator<=>(const Debut&, const Debut&) = default;
};

/// One series of a chart.
struct ChartSeries {
  /// Never null. It aliases into its owner's Displayed::shared().
  std::shared_ptr<const view::ShownSeries> series;
  view::StationRef owner;
  ChartColor color;
  /// What it is told by: "Observed", or the station's name in compare. Not
  /// what the user did to it, which full_label adds.
  QString label;
  /// Whether it is drawn before the user says otherwise: in Details every
  /// series but the residual (ShownSeries::visible), in compare as the set has
  /// it (Member::shown).
  bool starts_visible = true;
  /// nullopt for lines that are there at once.
  std::optional<Debut> debut = std::nullopt;
  /// As the user draws its layer; solid for a catalog's.
  view::LineStyle line = view::LineStyle::solid;
};

/// What its line is stroked with while that can be seen (view::drawn_pattern),
/// and its swatches always.
[[nodiscard]] view::LinePattern pattern_of(const ChartSeries& series);

/// Its name in the readout, the legend and the description: its label, and how
/// the user moved it (view::ShownSeries::note), "Observed, raised 0.12 m".
[[nodiscard]] QString full_label(const ChartSeries& series);

/// Whether two contents' series are the same one, perhaps in other units or
/// over another time, or shifted by the user: of the same station, role,
/// quantity and label. A run is told by its station: its label is its layer's
/// name, which the user can change.
[[nodiscard]] bool same_series(const ChartSeries& a, const ChartSeries& b);

/// Whether they are drawn alike: the same series in the same order, colors,
/// styles and labels.
[[nodiscard]] bool look_alike(std::span<const ChartSeries> a,
                              std::span<const ChartSeries> b);

/// Each series of `next` as visible as the same one was in `before`, and one
/// that was not there as it starts. `visible` has a flag for each of
/// `before`.
[[nodiscard]] std::vector<bool> kept_visibility(
    std::span<const ChartSeries> next, std::span<const ChartSeries> before,
    const std::vector<bool>& visible);

/// How the series share panes: a way of drawing a content, each drawing's own
/// (ChartSurface::stacked, PictureInputs::layout), and no part of it.
enum class PaneLayout : std::uint8_t {
  overlay,  ///< one pane per value axis (view::axis_groups)
  stacked,  ///< one pane per station and value axis (view::member_panes)
};

/// ChartContent::make refused a zone table: it does not cover the chart's
/// span, so ticks and times beyond it would be guesses (view::ZoneOffsets).
struct ZoneDoesNotCover {
  core::TimeRange span;
  friend constexpr bool operator==(const ZoneDoesNotCover&,
                                   const ZoneDoesNotCover&) = default;
};

/// The series of a chart, the zone it shows times in and the time it spans.
/// Invariants, kept by make: the zone covers the span, no series is null, and
/// the panes are those of the series. The default has no series and no
/// span: nothing to draw. Copying it shares the series.
class ChartContent {
 public:
  struct Fields {
    std::vector<ChartSeries> series;
    view::ZoneOffsets zone;
    /// The time the chart spans; nullopt for none, when there is nothing to
    /// see. It need not hold every sample: what lies outside is not reached.
    /// In Details it is view::chart_span, all of a station's data; in compare
    /// the set's range (CompareChartFeed).
    std::optional<core::TimeRange> span;
  };

  ChartContent() = default;

  /// `f.zone` must cover `f.span`: app::zone_offsets over it does. A refusal is
  /// a mistake of the caller, never of the user's data. Precondition: no series
  /// is null.
  [[nodiscard]] static std::expected<ChartContent, ZoneDoesNotCover> make(
      Fields f);

  /// A series' index here is its identity everywhere in the chart:
  /// visibility, panes, lines and readout.
  [[nodiscard]] std::span<const ChartSeries> series() const& noexcept {
    return series_;
  }
  [[nodiscard]] std::span<const ChartSeries> series() const&& = delete;

  [[nodiscard]] const view::ZoneOffsets& zone() const& noexcept {
    return zone_;
  }
  [[nodiscard]] const view::ZoneOffsets& zone() const&& = delete;

  /// The time the chart spans (Fields::span).
  [[nodiscard]] const std::optional<core::TimeRange>& span() const noexcept {
    return span_;
  }

  /// The panes of all the series in a layout, hidden ones included
  /// (view::shown_groups drops those with nothing shown).
  [[nodiscard]] const std::vector<view::AxisGroup>& panes(
      PaneLayout layout) const& noexcept {
    return layout == PaneLayout::overlay ? overlay_ : stacked_;
  }
  [[nodiscard]] const std::vector<view::AxisGroup>& panes(
      PaneLayout layout) const&& = delete;

  /// The same with `debut` as every series', or with `line`.
  [[nodiscard]] ChartContent with_debut(std::optional<Debut> debut) const;
  [[nodiscard]] ChartContent with_line(view::LineStyle line) const;

  /// The smallest median step of the series (PlotSeries::step), hidden ones
  /// included, so that hiding one never moves the window; nullopt when none
  /// has one.
  [[nodiscard]] std::optional<core::Time::duration> smallest_step() const;

 private:
  std::vector<ChartSeries> series_;
  view::ZoneOffsets zone_ = view::ZoneOffsets::utc();
  std::optional<core::TimeRange> span_;
  std::vector<view::AxisGroup> overlay_;
  std::vector<view::AxisGroup> stacked_;
};

/// The content of `series` over `span` with its times in `zone`, by a table of
/// the zone made for it (app::zone_offsets, which says where to run this),
/// since a zone followed from the system can become another one. It throws
/// where make would refuse, which a table made for the span never does.
/// Precondition: no series is null.
[[nodiscard]] ChartContent content_in_zone(
    std::vector<ChartSeries> series, const QTimeZone& zone,
    const std::optional<core::TimeRange>& span);

}  // namespace mov::app

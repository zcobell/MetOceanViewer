// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "mov/core/meta.hpp"
#include "mov/core/provider/gauge.hpp"
#include "mov/core/series_ops.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/core/units.hpp"
#include "mov/view/dash.hpp"
#include "mov/view/line_style.hpp"
#include "mov/view/plot_series.hpp"
#include "mov/view/series_origin.hpp"
#include "mov/view/value_axis.hpp"
#include "mov/view/value_digits.hpp"

/// What the Details panel shows of a fetched station's series
/// (docs/gui-design.md §4.4, §4.7): the series in the display units with their
/// drawings (docs/chart-design.md §5.1), the stat tiles and the footer's count
/// and interval. A pure function of the series and the unit system, run on a
/// worker (§3.4 rule 1); app formats the result for display.
namespace mov::view {

/// A series' part in the panel: its color in the chart (Tokens' series
/// colors) and its label.
enum class SeriesRole : std::uint8_t {
  observed,
  predicted,
  /// Observed minus predicted, derived here.
  residual,
  /// A series of a model run, whatever it is of: it was not measured.
  model,
  /// A run's series less what was observed, for the comparison of stations.
  /// Never one of a DisplayedSeries.
  model_minus_observed,
  /// Any other series (a met product, a USGS series, an NDBC column).
  other,
};

/// Whether a series of `role` comes of a measurement: it has no sample after
/// now, where a prediction and a run go on.
[[nodiscard]] constexpr bool is_measured(SeriesRole role) noexcept {
  switch (role) {
    case SeriesRole::observed:
    case SeriesRole::residual:
    case SeriesRole::model_minus_observed:
    case SeriesRole::other:
      return true;
    case SeriesRole::predicted:
    case SeriesRole::model:
      return false;
  }
  std::unreachable();  // the switch is total
}

/// Whether a series of `role` is a difference of two: its largest value is no
/// peak, and can be below 0.
[[nodiscard]] constexpr bool is_difference(SeriesRole role) noexcept {
  return role == SeriesRole::residual or
         role == SeriesRole::model_minus_observed;
}

/// The pattern of a series of `role` whose layer is drawn in `style`: a
/// prediction has its own in any layer.
[[nodiscard]] constexpr LinePattern pattern_of(SeriesRole role,
                                               LineStyle style) noexcept {
  return role == SeriesRole::predicted ? LinePattern::short_dashes
                                       : pattern_of(style);
}

/// A shown series' color: an index into Tokens.seriesColors, which holds
/// series_color_count colors. The observed, predicted and residual series
/// have theirs (0, 1, 2); the other series and those of a run take the rest in
/// their order, starting over after the last, so that three wind series differ.
struct SeriesColor {
  std::uint8_t index;
  friend constexpr bool operator==(SeriesColor, SeriesColor) = default;
};

/// The number of Tokens.seriesColors (tests/ui/test_tokens.cpp pins it).
inline constexpr std::uint8_t series_color_count = 7;

/// The color of a series of `role`; `other_index` counts the series before it
/// that have no color of their own (other, model).
[[nodiscard]] constexpr SeriesColor series_color(
    SeriesRole role, std::size_t other_index) noexcept {
  constexpr std::uint8_t own = 3;  // observed, predicted, residual
  switch (role) {
    case SeriesRole::observed:
      return {0};
    case SeriesRole::predicted:
      return {1};
    case SeriesRole::residual:
    case SeriesRole::model_minus_observed:
      return {2};
    case SeriesRole::model:
    case SeriesRole::other:
      break;
  }
  return {static_cast<std::uint8_t>(
      own + (other_index % (series_color_count - own)))};
}

/// A fetched series' part. Not a residual: display_series alone makes that,
/// so a list holds at most one, and none beside a residual_error.
enum class InputRole : std::uint8_t { observed, predicted, model, other };

[[nodiscard]] constexpr SeriesRole series_role(InputRole role) noexcept {
  switch (role) {
    case InputRole::observed:
      return SeriesRole::observed;
    case InputRole::predicted:
      return SeriesRole::predicted;
    case InputRole::model:
      return SeriesRole::model;
    case InputRole::other:
      break;
  }
  return SeriesRole::other;
}

/// What the user did to a series, in words; both empty for one as it was
/// fetched or read.
struct SeriesNote {
  /// How it was moved: "raised 0.12 m, 1 h later". The legend adds it to the
  /// series' name.
  std::string moved{};
  /// What the file did not say of it: "unit m and datum MSL stated". Only a
  /// file that is written tells it (MemberNotes::altered).
  std::string stated{};

  [[nodiscard]] bool empty() const noexcept {
    return moved.empty() and stated.empty();
  }
  friend bool operator==(const SeriesNote&, const SeriesNote&) = default;
};

/// A series' note and what the series is called in that of a difference.
struct NamedNote {
  std::string_view name;
  const SeriesNote& note;
};
/// What was done to the two series of a difference: "observed raised 0.12 m,
/// predicted 1 h later".
[[nodiscard]] SeriesNote note_of_difference(const NamedNote& of,
                                            const NamedNote& less);

/// A fetched series and its part, as the provider's result gives it.
struct SeriesInput {
  core::TimeSeries series;
  InputRole role;
  /// core::gauge::surface_of a plain gauge's heights; nullopt of every other
  /// series. Without a default: a gauge's that is forgotten would share its
  /// axis with another zero.
  std::optional<core::gauge::Surface> surface;
  SeriesNote note{};
  SeriesOrigin origin{};
  /// The digits its values come with, where the values no longer say so
  /// (adjusted_digits); nullopt for those of the values.
  std::optional<ValueDigits> digits{};
  friend bool operator==(const SeriesInput&, const SeriesInput&) = default;
};

/// A series as the panel shows it, with its drawing: the series, in the
/// display units when its unit converts (core::convert), else as fetched
/// (its metadata always names the unit its values are in), and the
/// PlotSeries the chart draws. Only make builds one, from the series alone,
/// so plot() is always PlotSeries::make(series()): the line drawn cannot be
/// another series', nor in other units. Its color follows from its role.
class ShownSeries {
 public:
  /// `series` as it is; `other_index` as series_color has it. O(n), up to
  /// about 15 ms for a year of minutes (PlotSeries::make): run it on the pool.
  /// Its digits are those of its values.
  [[nodiscard]] static ShownSeries make(core::TimeSeries series,
                                        SeriesRole role,
                                        std::size_t other_index);
  /// The same of values that were computed from ones with `digits`, by a
  /// conversion or a subtraction, and have none of their own; `origin` and
  /// `note` as SeriesInput has them.
  [[nodiscard]] static ShownSeries make(
      core::TimeSeries series, SeriesRole role, std::size_t other_index,
      ValueDigits digits, SeriesOrigin origin = {}, SeriesNote note = {});
  /// The same series, not visible().
  [[nodiscard]] ShownSeries hidden_at_first() && {
    hidden_at_first_ = true;
    return std::move(*this);
  }

  /// The same series, whose SeriesInput has `surface`.
  [[nodiscard]] ShownSeries measured_from(
      std::optional<core::gauge::Surface> surface) && {
    surface_ = std::move(surface);
    return std::move(*this);
  }
  [[nodiscard]] const std::optional<core::gauge::Surface>& surface()
      const& noexcept {
    return surface_;
  }
  [[nodiscard]] const std::optional<core::gauge::Surface>& surface() const&& =
      delete;

  ShownSeries(const ShownSeries&) = default;
  ShownSeries(ShownSeries&&) = default;
  /// Copies, then moves: a copy that throws leaves the old series with its
  /// own drawing.
  ShownSeries& operator=(const ShownSeries& other) {
    return *this = ShownSeries{other};
  }
  ShownSeries& operator=(ShownSeries&&) = default;
  ~ShownSeries() = default;

  /// Every sample, Missing and Dry ones included.
  [[nodiscard]] const core::TimeSeries& series() const& noexcept {
    return series_;
  }
  [[nodiscard]] const core::TimeSeries& series() const&& = delete;

  /// Its value samples, packed for drawing.
  [[nodiscard]] const PlotSeries& plot() const& noexcept { return plot_; }
  [[nodiscard]] const PlotSeries& plot() const&& = delete;

  /// swing_time(plot()): whether its dashes can be seen (dashes_show).
  [[nodiscard]] std::optional<SwingTime> swing() const noexcept {
    return swing_;
  }

  /// The decimals its values come with, in its unit.
  [[nodiscard]] ValueDigits digits() const noexcept { return digits_; }
  /// How a value of it is written that is read by itself, as in the table:
  /// the same wherever the chart is, and never without a decimal that the
  /// data have. O(log n).
  [[nodiscard]] LabelNotation notation() const;

  /// SeriesInput::note; of a residual, what was done to its two series.
  [[nodiscard]] const SeriesNote& note() const& noexcept { return note_; }
  [[nodiscard]] const SeriesNote& note() const&& = delete;

  [[nodiscard]] SeriesRole role() const noexcept { return role_; }
  [[nodiscard]] const SeriesOrigin& origin() const& noexcept { return origin_; }
  [[nodiscard]] const SeriesOrigin& origin() const&& = delete;
  [[nodiscard]] SeriesColor color() const noexcept { return color_; }
  /// Drawn until the user says otherwise: every series but the residual and
  /// the components of a speed (display_series).
  [[nodiscard]] bool visible() const noexcept {
    return role_ != SeriesRole::residual and not hidden_at_first_;
  }

  friend bool operator==(const ShownSeries&, const ShownSeries&) = default;

 private:
  ShownSeries(core::TimeSeries series, SeriesRole role, SeriesColor color,
              ValueDigits digits, SeriesOrigin origin, SeriesNote note)
      : series_{std::move(series)},
        plot_{PlotSeries::make(series_)},
        swing_{swing_time(plot_)},
        role_{role},
        color_{color},
        digits_{digits},
        origin_{origin},
        note_{std::move(note)} {}

  core::TimeSeries series_;
  /// Each made from the one before it, which is declared (so initialized)
  /// first.
  PlotSeries plot_;
  std::optional<SwingTime> swing_;
  SeriesRole role_;
  SeriesColor color_;
  ValueDigits digits_;
  SeriesOrigin origin_;
  SeriesNote note_;
  std::optional<core::gauge::Surface> surface_;
  bool hidden_at_first_ = false;
};

/// The value a series is told by, and when: its highest, of an air pressure its
/// lowest (core::peak_is_lowest), or of a difference the one of largest
/// magnitude, with its sign; the first where several are equal.
/// `within` a range, or of all of them for nullopt. nullopt without a value
/// there, and for a direction (core::is_direction). O(log n): from plot()'s
/// index.
[[nodiscard]] std::optional<core::Extreme> peak_of(
    const ShownSeries& shown, const std::optional<core::TimeRange>& within);

/// What the difference of a run and a gauge is called, wherever it is named.
inline constexpr std::string_view model_minus_observed_label =
    "Model \xE2\x88\x92 observed";

/// What a stat tile shows.
enum class TileKind : std::uint8_t {
  peak_observed,
  peak_predicted,
  /// The residual of largest magnitude, with its sign.
  largest_residual,
  highest,
  lowest,
  mean,
};

/// The tile's label: "Peak observed", ..., "Mean".
[[nodiscard]] constexpr std::string_view label(TileKind kind) noexcept {
  switch (kind) {
    case TileKind::peak_observed:
      return "Peak observed";
    case TileKind::peak_predicted:
      return "Peak predicted";
    case TileKind::largest_residual:
      return "Largest residual";
    case TileKind::highest:
      return "Highest";
    case TileKind::lowest:
      return "Lowest";
    case TileKind::mean:
      break;
  }
  return "Mean";
}

/// One stat tile: a value of a shown series, in its unit.
struct StatTile {
  TileKind kind;
  /// The series it is of, by its place in DisplayedSeries::series.
  std::size_t series;
  double value;
  std::optional<core::Unit> unit;
  /// How the series' values are written (ShownSeries::notation).
  LabelNotation notation;
  /// When the value was measured; none for the mean.
  std::optional<core::Time> at;
  friend bool operator==(const StatTile&, const StatTile&) = default;
};

/// The panel's series, tiles and footer facts.
struct DisplayedSeries {
  /// The inputs in display_series' order, then the residual of an observed
  /// and predicted pair when it is defined (core::residual).
  std::vector<ShownSeries> series;
  /// Why an observed and predicted pair has no residual; none when `series`
  /// holds one, and without a pair.
  std::optional<core::ResidualErrc> residual_error;
  /// For an observed and predicted pair: peak observed, peak predicted
  /// and largest residual. Otherwise the first series' highest, lowest and
  /// mean. A series without a value gives no tile, and neither does a
  /// direction, whose highest, lowest and mean say nothing.
  std::vector<StatTile> tiles;
  /// The values of the first series (Missing and Dry samples excluded).
  std::size_t values = 0;
  /// The first series' median time step (view::median_step, saturated);
  /// none with fewer than two times. The cadence of all its samples, so a
  /// series with one value among Missing samples has one, where
  /// PlotSeries::step(), the line's step, has none. The footer words this
  /// one.
  std::optional<core::Time::duration> interval;
  friend bool operator==(const DisplayedSeries&,
                         const DisplayedSeries&) = default;
};

/// The series shown in `units` with their tiles. Total: a series whose
/// unit does not convert is shown in its own unit.
///
/// They keep the inputs' order, but for a speed that is computed from two
/// components (FromComponents), since people read a wind or a current by it: it
/// stands in the place of the first of the two, with the direction computed
/// from them after it, and the two come after all others and are hidden at
/// first. A direction alone moves nothing.
[[nodiscard]] DisplayedSeries display_series(std::vector<SeriesInput> inputs,
                                             core::UnitSystem units);

/// The tiles of `series`, as DisplayedSeries::tiles has them, of the values
/// `within` a range; of all for nullopt. A series without a value there gives
/// none. O(n) where a mean is among them.
[[nodiscard]] std::vector<StatTile> tiles_of(
    std::span<const ShownSeries> series,
    const std::optional<core::TimeRange>& within);

/// The series' label: "Observed", "Predicted" or "Residual" by its role;
/// for any other its metadata's label, else its quantity's long name. Its note
/// is apart (ShownSeries::note).
[[nodiscard]] std::string series_label(const ShownSeries& shown);

/// The chart's title for a series: its registry quantity's long name
/// ("Water level"), else its label, else "Values".
[[nodiscard]] std::string quantity_title(const core::SeriesMeta& meta);

/// The chart's unit line: "m above MLLW", "kn", "above MLLW" of a series whose
/// unit nobody says, or empty when it has neither.
[[nodiscard]] std::string unit_line(const core::SeriesMeta& meta);

/// A time step as the footer words it: "6-min", "1-h", "30-s", "1-day";
/// a step of no whole unit in seconds ("1500-ms" is "1.5-s").
[[nodiscard]] std::string interval_label(core::Time::duration step);

}  // namespace mov::view

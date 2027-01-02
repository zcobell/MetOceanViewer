// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2027 Zach Cobell

#pragma once

#include <algorithm>
#include <chrono>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/datum.hpp"
#include "mov/core/datum_shift.hpp"
#include "mov/core/meta.hpp"
#include "mov/core/provider/capabilities.hpp"
#include "mov/core/provider/network.hpp"
#include "mov/core/provider/query_range.hpp"
#include "mov/core/provider/station_type.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/station.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/units.hpp"

/// What the plain gauge networks (PlainGauge) share: the series a station
/// offers, the surface each is measured from, a request for some of them and
/// its answer.
namespace mov::core::gauge {

/// The longest SeriesKey.
inline constexpr std::size_t max_series_key_bytes = 128;

/// The network's own name of a series ("W", "level-stage-i-15_min-mASD"). Not
/// empty, UTF-8 without a control character, and no comma, at which the
/// command line splits a list of them.
class SeriesKey {
 public:
  [[nodiscard]] static std::expected<SeriesKey, StationIdError> make(
      std::string text);

  [[nodiscard]] std::string_view view() const& noexcept { return text_; }
  [[nodiscard]] std::string_view view() const&& = delete;

  friend auto operator<=>(const SeriesKey&, const SeriesKey&) = default;

 private:
  explicit SeriesKey(std::string text) noexcept : text_{std::move(text)} {}

  std::string text_;
};

/// One or more keys, sorted, each once: two requests for the same series are
/// equal, in whatever order they were asked.
class SeriesKeys {
 public:
  /// nullopt for none.
  [[nodiscard]] static std::optional<SeriesKeys> make(
      std::vector<SeriesKey> keys);
  /// Of one key.
  explicit SeriesKeys(SeriesKey key) { keys_.push_back(std::move(key)); }

  [[nodiscard]] std::span<const SeriesKey> view() const& noexcept {
    return keys_;
  }
  [[nodiscard]] std::span<const SeriesKey> view() const&& = delete;
  [[nodiscard]] bool contains(const SeriesKey& key) const noexcept;

  friend bool operator==(const SeriesKeys&, const SeriesKeys&) = default;

 private:
  explicit SeriesKeys(std::vector<SeriesKey> keys) noexcept
      : keys_{std::move(keys)} {}

  std::vector<SeriesKey> keys_;
};

/// The heights known of a zero from a time on, until the next Heights.
struct Heights {
  /// nullopt: the agency does not say.
  std::optional<Time> since;
  /// It may know the native datum alone: a stretch of unknown height, whose
  /// values are on no other datum.
  DatumTable table;
  friend bool operator==(const Heights&, const Heights&) = default;
};

/// The surface that one series' heights are measured from, and the heights
/// known of it. A gauge's zero moves when it is moved or leveled again, so the
/// heights hold from a time on. It belongs to the series and not to the
/// station: two series of one station may have two zeros, each called STND.
class Zero {
 public:
  enum class Error : std::uint8_t {
    empty,              // no heights
    lacks_native,       // a table does not know the native datum
    not_in_time_order,  // or two of one time, or one with none not the first
  };
  [[nodiscard]] static std::expected<Zero, Error> make(
      VerticalDatum native, std::vector<Heights> heights);
  /// Of a surface whose height above any other is not known.
  [[nodiscard]] static Zero unknown(VerticalDatum native);
  /// What two answers of one service know of one zero: the heights of both, by
  /// time. Those of one time are one table, which takes `a`'s height where
  /// the two differ by the rounding of their numbers. nullopt where they
  /// differ by more, or have two native datums: nobody can say which is right.
  [[nodiscard]] static std::optional<Zero> joined(const Zero& a, const Zero& b);

  [[nodiscard]] VerticalDatum native() const noexcept { return native_; }
  [[nodiscard]] std::span<const Heights> heights() const& noexcept {
    return heights_;
  }
  [[nodiscard]] std::span<const Heights> heights() const&& = delete;
  /// Whether values can be put on `to`, at some time at least.
  [[nodiscard]] bool reaches(VerticalDatum to) const noexcept;

  friend bool operator==(const Zero&, const Zero&) = default;

 private:
  Zero(VerticalDatum native, std::vector<Heights> heights) noexcept
      : native_{native}, heights_{std::move(heights)} {}

  VerticalDatum native_;
  std::vector<Heights> heights_;
};

enum class Role : std::uint8_t { observed, predicted };

/// One series that a station offers, as its catalog entry lists it.
struct OfferedSeries {
  SeriesKey key;
  /// The menu's words: "Downstream stage".
  StationText label;
  QuantityId quantity;
  /// As the network's parser gives the values.
  Unit unit;
  Role role;
  /// Of an observed series: its prediction.
  std::optional<SeriesKey> predicted_by;
  /// Exactly when the values are heights, to which a datum applies.
  /// Zero::unknown where nobody gave its height.
  std::optional<Zero> zero;
  ValidRange days;
  friend bool operator==(const OfferedSeries&, const OfferedSeries&) = default;
};

/// The keys of one row of the menu: the series, and its prediction with it.
[[nodiscard]] SeriesKeys keys_of(const OfferedSeries& series);

/// What a station offers, in the order of its menu: the first is the default.
class OfferedSet {
 public:
  enum class Error : std::uint8_t {
    empty,
    repeated_key,
    /// A predicted_by that names no predicted series of the set, or that a
    /// predicted series has.
    bad_prediction,
    /// A zero of a series that is not a height: one of a quantity that has a
    /// datum (core::datum_applicable), in a unit of length.
    zero_of_no_height,
    height_without_zero,
  };
  [[nodiscard]] static std::expected<OfferedSet, Error> make(
      std::vector<OfferedSeries> series);

  [[nodiscard]] std::span<const OfferedSeries> view() const& noexcept {
    return series_;
  }
  [[nodiscard]] std::span<const OfferedSeries> view() const&& = delete;
  /// nullptr when the station does not offer it.
  [[nodiscard]] const OfferedSeries* find(const SeriesKey& key) const& noexcept;
  [[nodiscard]] const OfferedSeries* find(const SeriesKey& key) const&& =
      delete;

  friend bool operator==(const OfferedSet&, const OfferedSet&) = default;

 private:
  explicit OfferedSet(std::vector<OfferedSeries> series) noexcept
      : series_{std::move(series)} {}

  std::vector<OfferedSeries> series_;
};

/// What is wanted of a station; the view keeps the datum beside it.
struct Query {
  SeriesKeys series;
  QueryRange range;
  friend bool operator==(const Query&, const Query&) = default;
};

/// The station does not offer the series.
struct NotOffered {
  SeriesKey series;
  friend bool operator==(const NotOffered&, const NotOffered&) = default;
};

/// Series that a station offers, over a range: a Wire need not expect a key
/// that its network does not have. It asks for no datum: values come on the
/// native one, and a change of datum is a change of how they are shown
/// (on_datum), which fetches nothing.
template <PlainGauge P>
class Request {
 public:
  /// NotOffered with the first series that is not in `offered`. Of a Query it
  /// is made by core::make_request.
  [[nodiscard]] static std::expected<Request, NotOffered> make(
      StationId<P> station, const OfferedSet& offered, SeriesKeys series,
      TimeRange range) {
    const auto missing =
        std::ranges::find_if(series.view(), [&offered](const SeriesKey& key) {
          return offered.find(key) == nullptr;
        });
    if (missing != series.view().end()) {
      return std::unexpected{NotOffered{.series = *missing}};
    }
    return Request{std::move(station), std::move(series), range};
  }

  [[nodiscard]] const StationId<P>& station() const& noexcept {
    return station_;
  }
  [[nodiscard]] const StationId<P>& station() const&& = delete;
  [[nodiscard]] const SeriesKeys& series() const& noexcept { return series_; }
  [[nodiscard]] const SeriesKeys& series() const&& = delete;
  [[nodiscard]] TimeRange range() const noexcept { return range_; }

  /// The same series of the station over another range.
  [[nodiscard]] Request over(TimeRange range) && {
    range_ = range;
    return std::move(*this);
  }

  friend bool operator==(const Request&, const Request&) = default;

 private:
  Request(StationId<P> station, SeriesKeys series, TimeRange range)
      : station_{std::move(station)},
        series_{std::move(series)},
        range_{range} {}

  StationId<P> station_;
  SeriesKeys series_;
  TimeRange range_;
};

/// Why a query makes no request.
using RequestProblem = std::variant<RangeOutOfBounds, NotOffered>;

/// One series of an answer, on its native datum.
struct Answered {
  TimeSeries series;
  /// The zero that came with the data. It is newer than the catalog's; nullopt
  /// when the service sends none.
  std::optional<Zero> zero;
  /// Each value is a mean over this long.
  std::optional<std::chrono::seconds> mean_over;
  friend bool operator==(const Answered&, const Answered&) = default;
};

/// By key, because a station may have two series of one quantity. A key that
/// was asked for and had no rows is absent.
struct Answer : std::map<SeriesKey, Answered> {
  using map::map;
  Answer() = default;
  Answer(const Answer&) = default;
  Answer& operator=(const Answer&) = default;
  /// noexcept, though the move of Microsoft's std::map may allocate: a move
  /// that may throw is a copy wherever std::move_if_noexcept decides (the
  /// providers' futures). A failed allocation here ends the process.
  Answer(Answer&&) noexcept = default;
  Answer& operator=(Answer&&) noexcept = default;
  ~Answer() = default;
};
static_assert(std::is_nothrow_move_constructible_v<Answer> and
              std::is_nothrow_move_assignable_v<Answer>);

/// The zero of an answered series: the one that came with it, else the
/// catalog's. nullptr for one that has neither. `offered` may be null: a
/// series that the catalog no longer lists.
[[nodiscard]] const Zero* zero_of(const Answered& answered,
                                  const OfferedSeries* offered) noexcept;

/// Which surface of its station a series' heights are above, on the datum that
/// they are shown on. Two series of one station are on one surface when theirs
/// are equal. Only STND names a surface of each series: its own zero. Every
/// other datum (chart datum too) is one surface of the station, whatever zero
/// the values were shifted from.
class Surface {
 public:
  friend bool operator==(const Surface&, const Surface&) = default;
  friend Surface surface_of(const SeriesKey& series, const Zero& zero,
                            VerticalDatum shown);

 private:
  Surface(VerticalDatum shown, std::optional<Zero> zero,
          std::optional<SeriesKey> series) noexcept
      : shown_{shown}, zero_{std::move(zero)}, series_{std::move(series)} {}

  VerticalDatum shown_;
  /// The zero that STND is here.
  std::optional<Zero> zero_;
  /// The series itself, when nothing is known that tells its zero from
  /// another.
  std::optional<SeriesKey> series_;
};
/// That of `series`, whose zero is `zero`, while it is shown on `shown`.
[[nodiscard]] Surface surface_of(const SeriesKey& series, const Zero& zero,
                                 VerticalDatum shown);

struct OnDatum {
  TimeSeries series;
  /// The time from which the height is known, when values before it became
  /// gaps.
  std::optional<Time> gaps_before;
  friend bool operator==(const OnDatum&, const OnDatum&) = default;
};

/// `series`, which is on zero.native(), on datum `to`: each value by the
/// heights of its time. One of a time whose height is not known becomes
/// Missing. On the native datum nothing changes. The errors are those of
/// core::shift; MissingOffset names `to` when no heights reach it, or the
/// series' own datum when it is not the zero's.
[[nodiscard]] std::expected<OnDatum, ShiftError> on_datum(TimeSeries series,
                                                          const Zero& zero,
                                                          VerticalDatum to);

}  // namespace mov::core::gauge

namespace mov::core {

/// What a plain gauge offers.
template <PlainGauge P>
struct Capabilities<P> {
  /// One of P's.
  StationType type;
  /// The station's own, beside the network's.
  std::optional<StationText> credit;
  gauge::OfferedSet series;
  friend bool operator==(const Capabilities&, const Capabilities&) = default;
};

/// The catalog's build says what a plain gauge is.
template <PlainGauge P>
[[nodiscard]] constexpr TypeSet station_types(
    const Capabilities<P>& caps) noexcept {
  return TypeSet{caps.type};
}

}  // namespace mov::core

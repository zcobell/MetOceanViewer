// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2027 Zach Cobell

#include "mov/core/provider/gauge.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <expected>
#include <functional>
#include <iterator>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "core_access.hpp"
#include "mov/core/datum.hpp"
#include "mov/core/datum_shift.hpp"
#include "mov/core/filter_map.hpp"
#include "mov/core/meta.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/sample.hpp"
#include "mov/core/station.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/core/traverse.hpp"
#include "mov/core/units.hpp"
#include "mov/core/utf8.hpp"
#include "series_rebuild.hpp"

namespace mov::core::gauge {

namespace {

/// Two heights of one service that differ by less are one, written with
/// different reference levels: agencies give them in millimeters at best.
constexpr Length height_rounding = Length::in(1e-4, LengthUnit::meter);

/// The heights above `native` that either table knows; nullopt where one datum
/// has two.
std::optional<DatumTable> table_of_both(VerticalDatum native,
                                        const DatumTable& first,
                                        const DatumTable& second) {
  const auto height_in = [native](const DatumTable& table,
                                  VerticalDatum datum) {
    return table.offset(datum, native);
  };
  // Not const: a filter_view remembers where it begins.
  auto known_to_second =
      every_vertical_datum |
      std::views::filter([&](VerticalDatum d) { return second.knows(d); });
  const auto is_other_height = [&](VerticalDatum datum) {
    const auto a = height_in(first, datum);
    const auto b = height_in(second, datum);
    return a and b and
           std::abs((*a - *b).as(LengthUnit::meter)) >
               height_rounding.as(LengthUnit::meter);
  };
  if (std::ranges::any_of(known_to_second, is_other_height)) {
    return std::nullopt;
  }
  if (std::ranges::all_of(known_to_second,
                          [&](VerticalDatum d) { return first.knows(d); })) {
    return first;
  }
  const auto heights =
      filter_map(every_vertical_datum, [&](VerticalDatum datum) {
        const DatumTable& from = first.knows(datum) ? first : second;
        const auto height = height_in(from, datum);
        return height ? std::optional{DatumHeight{.datum = datum,
                                                  .height = *height}}
                      : std::nullopt;
      });
  const auto both = DatumTable::from_heights(native, heights);
  return both ? std::optional{*both} : std::nullopt;
}

}  // namespace

std::expected<SeriesKey, StationIdError> SeriesKey::make(std::string text) {
  if (text.empty()) {
    return std::unexpected{StationIdError::empty};
  }
  const auto is_refused = [](char c) {
    const auto byte = static_cast<unsigned char>(c);
    return byte < 0x20 or byte == 0x7F or c == ',';
  };
  if (text.size() > max_series_key_bytes or not is_valid_utf8(text) or
      std::ranges::any_of(text, is_refused)) {
    return std::unexpected{StationIdError::invalid};
  }
  return SeriesKey{std::move(text)};
}

std::optional<SeriesKeys> SeriesKeys::make(std::vector<SeriesKey> keys) {
  if (keys.empty()) {
    return std::nullopt;
  }
  std::ranges::sort(keys);
  const auto repeats = std::ranges::unique(keys);
  keys.erase(repeats.begin(), repeats.end());
  return SeriesKeys{std::move(keys)};
}

bool SeriesKeys::contains(const SeriesKey& key) const noexcept {
  return std::ranges::binary_search(keys_, key);
}

std::expected<Zero, Zero::Error> Zero::make(VerticalDatum native,
                                            std::vector<Heights> heights) {
  if (heights.empty()) {
    return std::unexpected{Error::empty};
  }
  if (not std::ranges::all_of(heights, [native](const Heights& h) {
        return h.table.knows(native);
      })) {
    return std::unexpected{Error::lacks_native};
  }
  // nullopt is less than every time: so is the first, and no other can be.
  if (std::ranges::adjacent_find(heights, std::ranges::greater_equal{},
                                 &Heights::since) != heights.end()) {
    return std::unexpected{Error::not_in_time_order};
  }
  return Zero{native, std::move(heights)};
}

Zero Zero::unknown(VerticalDatum native) {
  // No heights, so none conflicts.
  return Zero{native,
              {Heights{.since = std::nullopt,
                       .table = DatumTable::from_heights(native, {}).value()}}};
}

std::optional<Zero> Zero::joined(const Zero& a, const Zero& b) {
  if (a.native() != b.native()) {
    return std::nullopt;
  }
  std::vector<Heights> all;
  all.reserve(a.heights_.size() + b.heights_.size());
  // In time order, and a's before b's of one time.
  std::ranges::merge(a.heights_, b.heights_, std::back_inserter(all), {},
                     &Heights::since, &Heights::since);
  return traverse(all | std::views::chunk_by(
                            [](const Heights& before, const Heights& after) {
                              return before.since == after.since;
                            }),
                  [&a](const auto& of_one_time) -> std::optional<Heights> {
                    const Heights& one = of_one_time.front();
                    if (std::ranges::size(of_one_time) == 1) {
                      return one;
                    }
                    return table_of_both(a.native(), one.table,
                                         of_one_time[1].table)
                        .transform([&one](const DatumTable& both) {
                          return Heights{.since = one.since, .table = both};
                        });
                  })
      .transform([&a](std::vector<Heights> heights) {
        return Zero{a.native(), std::move(heights)};
      });
}

bool Zero::reaches(VerticalDatum to) const noexcept {
  return std::ranges::any_of(
      heights_, [to](const Heights& h) { return h.table.knows(to); });
}

SeriesKeys keys_of(const OfferedSeries& series) {
  const SeriesKeys own{series.key};
  return series.predicted_by
      .and_then([&](const SeriesKey& prediction) {
        return SeriesKeys::make({series.key, prediction});
      })
      .value_or(own);
}

std::expected<OfferedSet, OfferedSet::Error> OfferedSet::make(
    std::vector<OfferedSeries> series) {
  if (series.empty()) {
    return std::unexpected{Error::empty};
  }
  const auto with_key = [&series](const SeriesKey& key) {
    return std::ranges::find(series, key, &OfferedSeries::key);
  };
  const auto is_repeat = [&](const OfferedSeries& s) {
    return &*with_key(s.key) != &s;
  };
  if (std::ranges::any_of(series, is_repeat)) {
    return std::unexpected{Error::repeated_key};
  }
  const auto badly_predicted = [&](const OfferedSeries& s) {
    if (not s.predicted_by) {
      return false;
    }
    const auto prediction = with_key(*s.predicted_by);
    return s.role != Role::observed or prediction == series.end() or
           prediction->role != Role::predicted or
           axis_quantity(prediction->quantity) != axis_quantity(s.quantity);
  };
  if (std::ranges::any_of(series, badly_predicted)) {
    return std::unexpected{Error::bad_prediction};
  }
  const auto is_height = [](const OfferedSeries& s) {
    return datum_applicable(s.quantity) and
           std::holds_alternative<LengthUnit>(s.unit);
  };
  const auto odd_zero =
      std::ranges::find_if(series, [&](const OfferedSeries& s) {
        return s.zero.has_value() != is_height(s);
      });
  if (odd_zero != series.end()) {
    return std::unexpected{odd_zero->zero ? Error::zero_of_no_height
                                          : Error::height_without_zero};
  }
  return OfferedSet{std::move(series)};
}

const OfferedSeries* OfferedSet::find(const SeriesKey& key) const& noexcept {
  const auto found = std::ranges::find(series_, key, &OfferedSeries::key);
  return found == series_.end() ? nullptr : &*found;
}

Surface surface_of(const SeriesKey& series, const Zero& zero,
                   VerticalDatum shown) {
  if (shown != VerticalDatum::stnd) {
    return Surface{shown, std::nullopt, std::nullopt};
  }
  const bool is_known =
      std::ranges::any_of(every_vertical_datum, [&zero](VerticalDatum datum) {
        return datum != zero.native() and zero.reaches(datum);
      });
  return Surface{shown, zero, is_known ? std::nullopt : std::optional{series}};
}

const Zero* zero_of(const Answered& answered,
                    const OfferedSeries* offered) noexcept {
  if (answered.zero) {
    return &*answered.zero;
  }
  return offered != nullptr and offered->zero ? &*offered->zero : nullptr;
}

std::expected<OnDatum, ShiftError> on_datum(TimeSeries series, const Zero& zero,
                                            VerticalDatum to) {
  const std::optional<Unit>& given = series.meta().unit();
  if (not given) {
    return std::unexpected{ShiftError{UnknownUnit{}}};
  }
  const auto* const length = std::get_if<LengthUnit>(&*given);
  if (length == nullptr) {
    return std::unexpected{ShiftError{NotALengthSeries{}}};
  }
  const LengthUnit unit = *length;
  auto rewrite = series.meta().rewrite_datum(detail::CoreAccess::key(), to);
  if (not rewrite) {
    return std::unexpected{ShiftError{UnknownSourceDatum{}}};
  }
  if (rewrite->from != zero.native()) {
    return std::unexpected{ShiftError{MissingOffset{rewrite->from}}};
  }
  if (to == zero.native()) {
    return OnDatum{.series = std::move(series), .gaps_before = std::nullopt};
  }
  if (not zero.reaches(to)) {
    return std::unexpected{ShiftError{MissingOffset{to}}};
  }

  const std::span<const Heights> heights = zero.heights();
  TimeSeriesParts parts = std::move(series).into_parts();
  // Each Heights holds for the samples from its start to the next one's.
  const auto start_of = [&times = parts.times](const Heights& h) {
    return h.since ? std::ranges::lower_bound(times, *h.since) - times.begin()
                   : std::ptrdiff_t{0};
  };
  std::vector<std::ptrdiff_t> starts =
      to_vector(heights | std::views::transform(start_of));
  starts.push_back(std::ssize(parts.samples));
  const auto change = [&samples = parts.samples](
                          std::ptrdiff_t first, std::ptrdiff_t last, auto how) {
    std::transform(samples.begin() + first, samples.begin() + last,
                   samples.begin() + first, how);
  };
  const auto to_gap = [](Sample s) -> Sample {
    return s.is_value() ? Sample{Missing{}} : s;
  };

  const auto reached = std::ranges::find_if(
      heights, [to](const Heights& h) { return h.table.knows(to); });
  const bool loses_values = std::ranges::any_of(
      parts.samples |
          std::views::take(
              starts[static_cast<std::size_t>(reached - heights.begin())]),
      &Sample::is_value);

  change(0, starts.front(), to_gap);
  for (const auto& [known, first, last] :
       std::views::zip(heights, starts, starts | std::views::drop(1))) {
    if (const auto offset = known.table.offset(zero.native(), to)) {
      change(first, last,
             [by = Affine{.scale = 1.0, .offset = offset->as(unit)}](Sample s) {
               return detail::apply_affine(by, s);
             });
    } else {
      change(first, last, to_gap);
    }
  }
  parts.meta = std::move(rewrite->meta);
  return OnDatum{.series = detail::assembled(std::move(parts)),
                 .gaps_before = loses_values ? reached->since : std::nullopt};
}

}  // namespace mov::core::gauge

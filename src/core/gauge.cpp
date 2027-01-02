// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2027 Zach Cobell

#include "mov/core/provider/gauge.hpp"

#include <algorithm>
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
#include "mov/core/meta.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/sample.hpp"
#include "mov/core/station.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/core/units.hpp"
#include "mov/core/utf8.hpp"
#include "series_rebuild.hpp"

namespace mov::core::gauge {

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
  const auto is_no_height = [](const OfferedSeries& s) {
    return s.zero and (not datum_applicable(s.quantity) or
                       not std::holds_alternative<LengthUnit>(s.unit));
  };
  if (std::ranges::any_of(series, is_no_height)) {
    return std::unexpected{Error::zero_of_no_height};
  }
  return OfferedSet{std::move(series)};
}

const OfferedSeries* OfferedSet::find(const SeriesKey& key) const& noexcept {
  const auto found = std::ranges::find(series_, key, &OfferedSeries::key);
  return found == series_.end() ? nullptr : &*found;
}

Surface surface_of(const SeriesKey& series, const Zero& zero) {
  const bool is_known =
      zero.native() != VerticalDatum::stnd or
      std::ranges::any_of(every_vertical_datum, [&zero](VerticalDatum datum) {
        return datum != zero.native() and zero.reaches(datum);
      });
  return {.zero = zero,
          .series = is_known ? std::nullopt : std::optional{series}};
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

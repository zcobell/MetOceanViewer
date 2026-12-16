// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/cli/coops_products.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <iterator>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "mov/cli/network_command.hpp"
#include "mov/core/ascii.hpp"
#include "mov/core/enum_table.hpp"
#include "mov/core/joined.hpp"
#include "mov/core/provider/capabilities.hpp"
#include "mov/core/provider/coops.hpp"

namespace mov::cli {

namespace {

namespace cc = core::coops;

/// The `--interval` tokens.
enum class Interval : std::uint8_t { m1, m5, m6, m10, m15, m30, h1 };
constexpr std::array<std::string_view, 7> interval_tokens{
    "1m", "5m", "6m", "10m", "15m", "30m", "1h"};
static_assert(static_cast<std::size_t>(Interval::h1) + 1 ==
              interval_tokens.size());

std::optional<Interval> interval_of(std::string_view token) {
  const auto it = std::ranges::find(interval_tokens, token);
  if (it == interval_tokens.end()) {
    return std::nullopt;
  }
  return static_cast<Interval>(it - interval_tokens.begin());
}

/// What a row makes.
enum class Family : std::uint8_t {
  observed,   // WaterLevel{ObservedLevel}
  predicted,  // WaterLevel{PredictedLevel}
  paired,     // WaterLevel{ObservedVsPredicted}
  met,        // Meteorological
  wind,       // Meteorological{wind} and a column
  air_gap     // AirGap
};

constexpr std::array<Interval, 3> observed_intervals{Interval::m6, Interval::h1,
                                                     Interval::m1};
constexpr std::array<Interval, 7> predicted_intervals{
    Interval::m6,  Interval::h1,  Interval::m1, Interval::m5,
    Interval::m10, Interval::m15, Interval::m30};
constexpr std::array<Interval, 2> met_intervals{Interval::m6, Interval::h1};

struct Row {
  std::string_view name;
  Family family;
  std::span<const Interval> intervals;
  cc::Met met = cc::Met::air_temperature;     // met only
  WindComponent wind = WindComponent::speed;  // wind only
};

// docs/providers-design.md section 9.1; the first interval is the default.
constexpr std::array rows{
    Row{.name = "water_level",
        .family = Family::observed,
        .intervals = observed_intervals},
    Row{.name = "predictions",
        .family = Family::predicted,
        .intervals = predicted_intervals},
    Row{.name = "observed_vs_predicted",
        .family = Family::paired,
        .intervals = met_intervals},
    Row{.name = "air_temperature",
        .family = Family::met,
        .intervals = met_intervals,
        .met = cc::Met::air_temperature},
    Row{.name = "water_temperature",
        .family = Family::met,
        .intervals = met_intervals,
        .met = cc::Met::water_temperature},
    Row{.name = "air_pressure",
        .family = Family::met,
        .intervals = met_intervals,
        .met = cc::Met::air_pressure},
    Row{.name = "humidity",
        .family = Family::met,
        .intervals = met_intervals,
        .met = cc::Met::humidity},
    Row{.name = "conductivity",
        .family = Family::met,
        .intervals = met_intervals,
        .met = cc::Met::conductivity},
    Row{.name = "salinity",
        .family = Family::met,
        .intervals = met_intervals,
        .met = cc::Met::salinity},
    Row{.name = "visibility",
        .family = Family::met,
        .intervals = met_intervals,
        .met = cc::Met::visibility},
    Row{.name = "wind_speed",
        .family = Family::wind,
        .intervals = met_intervals,
        .wind = WindComponent::speed},
    Row{.name = "wind_direction",
        .family = Family::wind,
        .intervals = met_intervals,
        .wind = WindComponent::direction},
    Row{.name = "wind_gust",
        .family = Family::wind,
        .intervals = met_intervals,
        .wind = WindComponent::gust},
    Row{.name = "air_gap", .family = Family::air_gap, .intervals = {}},
};

constexpr std::array<std::string_view, rows.size()> product_names = [] {
  std::array<std::string_view, rows.size()> out{};
  std::ranges::transform(rows, out.begin(), &Row::name);
  return out;
}();

/// A datum and the name `--datum` takes for it; one row per datum, in
/// enumerator order.
struct DatumRow {
  cc::Datum datum;
  std::string_view name;
};

constexpr std::array datum_rows{
    DatumRow{.datum = cc::Datum::mhhw, .name = "mhhw"},
    DatumRow{.datum = cc::Datum::mhw, .name = "mhw"},
    DatumRow{.datum = cc::Datum::mtl, .name = "mtl"},
    DatumRow{.datum = cc::Datum::msl, .name = "msl"},
    DatumRow{.datum = cc::Datum::mlw, .name = "mlw"},
    DatumRow{.datum = cc::Datum::mllw, .name = "mllw"},
    DatumRow{.datum = cc::Datum::navd88, .name = "navd88"},
    DatumRow{.datum = cc::Datum::stnd, .name = "stnd"},
    DatumRow{.datum = cc::Datum::igld85, .name = "igld85"},
};
static_assert(datum_rows.size() == cc::every_datum.size() and
              core::indexed_by_enumerator(datum_rows, &DatumRow::datum));

/// The names alone, for coops_datum_names' span.
constexpr std::array<std::string_view, datum_rows.size()> datum_names = [] {
  std::array<std::string_view, datum_rows.size()> out{};
  std::ranges::transform(datum_rows, out.begin(), &DatumRow::name);
  return out;
}();

const Row* row_of(std::string_view product) {
  const auto it = std::ranges::find(rows, product, &Row::name);
  return it == rows.end() ? nullptr : &*it;
}

bool is_water_level(Family f) {
  return f == Family::observed or f == Family::predicted or f == Family::paired;
}

cc::Observed observed_of(Interval i) {
  switch (i) {
    case Interval::h1:
      return cc::Observed::hourly;
    case Interval::m1:
      return cc::Observed::one_minute;
    case Interval::m5:
    case Interval::m6:
    case Interval::m10:
    case Interval::m15:
    case Interval::m30:
      break;
  }
  return cc::Observed::six_minute;  // the row allows 6m, 1h and 1m only
}

cc::PredictionInterval predicted_of(Interval i) {
  switch (i) {
    case Interval::m1:
      return cc::PredictionInterval::one;
    case Interval::m5:
      return cc::PredictionInterval::five;
    case Interval::m6:
      return cc::PredictionInterval::six;
    case Interval::m10:
      return cc::PredictionInterval::ten;
    case Interval::m15:
      return cc::PredictionInterval::fifteen;
    case Interval::m30:
      return cc::PredictionInterval::thirty;
    case Interval::h1:
      break;
  }
  return cc::PredictionInterval::sixty;
}

cc::MetInterval met_of(Interval i) {
  return i == Interval::h1 ? cc::MetInterval::hourly
                           : cc::MetInterval::six_minute;
}

cc::PairedGrid grid_of(Interval i) {
  return i == Interval::h1 ? cc::PairedGrid::hourly
                           : cc::PairedGrid::six_minute;
}

/// A water-level row's product at an interval it allows.
cc::WaterLevel water_level_of(const Row& row, Interval interval,
                              cc::Datum datum) {
  switch (row.family) {
    case Family::predicted:
      return cc::WaterLevel{
          .kind = cc::PredictedLevel{.interval = predicted_of(interval)},
          .datum = datum};
    case Family::paired:
      return cc::WaterLevel{
          .kind = cc::ObservedVsPredicted{.grid = grid_of(interval)},
          .datum = datum};
    case Family::observed:
    case Family::met:
    case Family::wind:
    case Family::air_gap:
      break;
  }
  return cc::WaterLevel{
      .kind = cc::ObservedLevel{.series = observed_of(interval)},
      .datum = datum};
}

/// Another row's choice at an interval it allows (none for air_gap).
std::optional<CoopsChoice> other_choice_of(const Row& row,
                                           std::optional<Interval> interval) {
  const cc::MetInterval met = met_of(interval.value_or(Interval::m6));
  switch (row.family) {
    case Family::met:
      return CoopsChoice::of(
          cc::Meteorological{.product = row.met, .interval = met});
    case Family::wind:
      return CoopsChoice::wind(met, row.wind);
    case Family::air_gap:
      return CoopsChoice::of(cc::AirGap{});
    case Family::observed:
    case Family::predicted:
    case Family::paired:
      break;
  }
  return std::nullopt;  // the water-level rows go through water_level_of
}

}  // namespace

std::span<const std::string_view> coops_product_names() noexcept {
  return product_names;
}

std::string allowed_intervals(std::string_view product) {
  const Row* row = row_of(product);
  if (row == nullptr) {
    return {};
  }
  return core::joined(row->intervals | std::views::transform([](Interval i) {
                        return interval_tokens[static_cast<std::size_t>(i)];
                      }),
                      ", ");
}

std::span<const std::string_view> coops_datum_names() noexcept {
  return datum_names;
}

std::string_view coops_datum_name(cc::Datum datum) noexcept {
  return datum_rows[std::to_underlying(datum)].name;  // indexed_by_enumerator
}

std::vector<std::string_view> served_datum_names(
    const core::Capabilities<core::provider::Coops>& caps) {
  // The station datum first when served (a station with an observed series).
  std::vector<std::string_view> out;
  if (core::serves(caps, cc::Datum::stnd)) {
    out.push_back(coops_datum_name(cc::Datum::stnd));
  }
  std::ranges::copy(datum_rows | std::views::filter([&caps](const DatumRow& r) {
                      return r.datum != cc::Datum::stnd and
                             core::serves(caps, r.datum);
                    }) | std::views::transform(&DatumRow::name),
                    std::back_inserter(out));
  return out;
}

std::optional<cc::Datum> parse_coops_datum(std::string_view text) noexcept {
  const auto found =
      std::ranges::find_if(datum_rows, [text](const DatumRow& r) {
        return core::ascii::equal_ignore_case(text, r.name) or
               core::ascii::equal_ignore_case(text, cc::wire_token(r.datum));
      });
  return found == datum_rows.end() ? std::nullopt : std::optional{found->datum};
}

std::expected<CoopsChoice, CoopsProductErrc> coops_product(
    std::string_view product, std::optional<std::string_view> interval,
    std::optional<cc::Datum> datum) {
  const Row* row = row_of(product);
  if (row == nullptr) {
    return std::unexpected{CoopsProductErrc::unknown_product};
  }
  if (row->intervals.empty() and interval) {
    return std::unexpected{CoopsProductErrc::interval_refused};
  }
  std::optional<Interval> chosen;
  if (interval) {
    chosen = interval_of(*interval);
    if (not chosen or
        std::ranges::find(row->intervals, *chosen) == row->intervals.end()) {
      return std::unexpected{CoopsProductErrc::interval_not_allowed};
    }
  } else if (not row->intervals.empty()) {
    chosen = row->intervals.front();
  }
  if (not is_water_level(row->family)) {
    if (datum) {
      return std::unexpected{CoopsProductErrc::datum_refused};
    }
    auto choice = other_choice_of(*row, chosen);
    if (not choice) {
      return std::unexpected{CoopsProductErrc::unknown_product};
    }
    return *std::move(choice);
  }
  if (not datum) {
    return std::unexpected{CoopsProductErrc::datum_required};
  }
  auto choice = CoopsChoice::of(
      water_level_of(*row, chosen.value_or(Interval::m6), *datum));
  if (not choice) {
    return std::unexpected{CoopsProductErrc::unknown_product};
  }
  return *std::move(choice);
}

}  // namespace mov::cli

// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2027 Zach Cobell

#include <algorithm>
#include <cstddef>
#include <expected>
#include <iterator>
#include <map>
#include <optional>
#include <ranges>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/datum.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/provider/gauge.hpp"
#include "mov/core/provider/station_type.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/station.hpp"
#include "mov/core/time.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/core/units.hpp"
#include "mov/fetch/error.hpp"
#include "mov/fetch/plan/kartverket.hpp"
#include "mov/io/read.hpp"
#include "mov/io/wire/service.hpp"

namespace mov::fetch::kartverket {

namespace {

namespace wk = io::wire::kartverket;
namespace cg = core::gauge;
using Gauge = core::GaugeStation<Kartverket>;
using Entry = io::CatalogEntry<Kartverket>;

[[nodiscard]] std::expected<wk::Values, Error> values_of(
    const cg::SeriesKeys& keys) {
  const cg::SeriesKey observed = wk::observed_key();
  const cg::SeriesKey predicted = wk::predicted_key();
  const auto unknown =
      std::ranges::find_if(keys.view(), [&](const cg::SeriesKey& key) {
        return key != observed and key != predicted;
      });
  if (unknown != keys.view().end()) {
    return std::unexpected{Error{UnknownSeries{.key = *unknown}}};
  }
  // There is at least one.
  return not keys.contains(predicted)  ? wk::Values::observed
         : not keys.contains(observed) ? wk::Values::predicted
                                       : wk::Values::both;
}

/// A wire reply as a parse's result.
template <class Page, class T, class Make>
[[nodiscard]] ParseResult<Page> lifted(wk::Reply<T> reply, Make make) {
  if (not reply) {
    return std::unexpected{lift_io(std::move(reply).error())};
  }
  return std::visit(
      core::Overloaded{[&](io::Read<T>& read) -> ParseResult<Page> {
                         return make(std::move(read.value))
                             .transform([&](SlotResult<Page> page) {
                               return io::Read<SlotResult<Page>>{
                                   .value = std::move(page),
                                   .warnings = std::move(read.warnings)};
                             });
                       },
                       [](io::wire::ServiceError& e) -> ParseResult<Page> {
                         return std::unexpected{refused(std::move(e))};
                       }},
      *reply);
}

[[nodiscard]] cg::OfferedSeries offered(cg::SeriesKey key, std::string label,
                                        core::Quantity quantity, cg::Role role,
                                        const cg::Zero& zero) {
  return {.key = std::move(key),
          .label = core::StationText::make(std::move(label))
                       .value_or(core::StationText{}),
          .quantity = quantity,
          .unit = core::Unit{core::LengthUnit::meter},
          .role = role,
          .predicted_by = role == cg::Role::observed
                              ? std::optional{wk::predicted_key()}
                              : std::nullopt,
          .zero = zero,
          .days = {}};
}

/// What every gauge offers: its level and the tide tables, both on `zero`.
[[nodiscard]] cg::OfferedSet offered_on(const cg::Zero& zero) {
  return cg::OfferedSet::make(
             {offered(wk::observed_key(), "Water level",
                      core::Quantity::water_level, cg::Role::observed, zero),
              offered(wk::predicted_key(), "Predicted tide",
                      core::Quantity::water_level_prediction,
                      cg::Role::predicted, zero)})
      .value();
}

using Tables = std::map<core::StationId<Kartverket>, core::DatumTable>;

/// The gauge's zero: of the levels that came, else the one in use, else one of
/// unknown height.
[[nodiscard]] cg::Zero zero_of(const core::StationId<Kartverket>& station,
                               const Tables& tables,
                               const io::Catalog<Kartverket>* current) {
  constexpr core::VerticalDatum native = core::VerticalDatum::cd;
  if (const auto found = tables.find(station); found != tables.end()) {
    return cg::Zero::make(native, {cg::Heights{.since = std::nullopt,
                                               .table = found->second}})
        .value_or(cg::Zero::unknown(native));
  }
  const auto* const entry =
      current != nullptr ? current->find(station) : nullptr;
  return entry != nullptr ? entry->caps.series.view().front().zero.value_or(
                                cg::Zero::unknown(native))
                          : cg::Zero::unknown(native);
}

}  // namespace

// ---- data ------------------------------------------------------------------

std::expected<std::vector<DataWire::Chunk>, Error> DataWire::chunks(
    const Request& request, core::Time now) {
  const auto values = values_of(request.series());
  if (not values) {
    return std::unexpected{values.error()};
  }
  const auto windows = wk::DataWindow::over(request.range());
  if (not windows) {
    return std::unexpected{Error{UnsupportedRange{.range = request.range()}}};
  }
  const auto is_due = [&](const wk::DataWindow& window) {
    return *values != wk::Values::observed or window.range().begin() <= now;
  };
  return core::to_vector(
      *windows | std::views::filter(is_due) |
      std::views::transform([&](const wk::DataWindow& window) {
        return Chunk{
            .station = request.station(), .values = *values, .window = window};
      }));
}

ParseResult<cg::Answer> DataWire::parse(const Chunk& chunk, const Body& body,
                                        const io::ReadContext& ctx) {
  using Result = std::expected<SlotResult<cg::Answer>, Error>;
  return lifted<cg::Answer>(
      wk::read_data(chunk.station, body.text, body.content_type, ctx),
      [](cg::Answer answer) -> Result {
        if (answer.empty()) {
          return Absent{};
        }
        return answer;
      });
}

// ---- catalog ---------------------------------------------------------------

std::vector<CatalogWire::Chunk> CatalogWire::next(
    const Chunk& /*chunk*/, const UnitOutcome<Page>& outcome) {
  const auto* const received = std::get_if<Received<Page>>(&outcome);
  const auto* const gauges =
      received != nullptr ? std::get_if<Gauges>(&received->first()) : nullptr;
  if (gauges == nullptr) {
    return {};
  }
  return core::to_vector(
      std::views::iota(std::size_t{0}, gauges->size()) |
      std::views::transform([gauges](std::size_t i) -> Chunk {
        return LevelsOf{.station = (*gauges)[i].id, .index = i};
      }));
}

UnitLabel CatalogWire::label(const Chunk& chunk) {
  const auto* const levels = std::get_if<LevelsOf>(&chunk);
  if (levels == nullptr) {
    return CatalogPart{.index = 0};
  }
  return DatumsPart{.index = static_cast<std::uint32_t>(levels->index)};
}

WireRequest CatalogWire::wire(const Chunk& chunk) {
  const auto* const levels = std::get_if<LevelsOf>(&chunk);
  return WireRequest{.target = levels == nullptr
                                   ? wk::station_list_target()
                                   : wk::levels_target(levels->station)};
}

ParseResult<CatalogWire::Page> CatalogWire::parse(const Chunk& chunk,
                                                  const Body& body,
                                                  const io::ReadContext& ctx) {
  using Result = std::expected<SlotResult<Page>, Error>;
  if (const auto* const levels = std::get_if<LevelsOf>(&chunk)) {
    return lifted<Page>(
        wk::read_levels(levels->station, body.text, body.content_type, ctx),
        [levels](const core::DatumTable& table) -> Result {
          return Page{Heights{.station = levels->station, .table = table}};
        });
  }
  return lifted<Page>(wk::read_station_list(body.text, body.content_type, ctx),
                      [](Gauges gauges) -> Result {
                        if (gauges.empty()) {
                          return std::unexpected{Error{NoData{}}};
                        }
                        return Page{std::move(gauges)};
                      });
}

io::Read<std::vector<Entry>> CatalogWire::entries(
    const gauge::CatalogRequest<Kartverket>& request, std::vector<Page> pages) {
  Gauges gauges;
  Tables tables;
  for (Page& page : pages) {
    std::visit(
        core::Overloaded{[&](Gauges& listed) { gauges = std::move(listed); },
                         [&](const Heights& heights) {
                           tables.emplace(heights.station, heights.table);
                         }},
        page);
  }
  return {.value = core::to_vector(
              gauges | std::views::transform([&](Gauge& gauge) {
                auto series = offered_on(
                    zero_of(gauge.id, tables, request.current.get()));
                return Entry{
                    .station = std::move(gauge),
                    .caps = {.type = core::StationType::kartverket_tide_gauge,
                             .credit = std::nullopt,
                             .series = std::move(series)}};
              })),
          .warnings = {}};
}

}  // namespace mov::fetch::kartverket

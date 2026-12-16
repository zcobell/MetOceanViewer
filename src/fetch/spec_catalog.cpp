// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <iterator>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/cancelled.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/provider/capabilities.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/station.hpp"
#include "mov/core/stop_token.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/core/total_size.hpp"
#include "mov/fetch/error.hpp"
#include "mov/fetch/paging.hpp"
#include "mov/fetch/plan/coops.hpp"
#include "mov/fetch/plan/usgs.hpp"
#include "mov/fetch/spec/catalog.hpp"
#include "mov/fetch/spec/coops.hpp"
#include "mov/fetch/spec/usgs.hpp"
#include "mov/fetch/spec/wire.hpp"
#include "mov/io/read.hpp"
#include "mov/io/warning.hpp"
#include "mov/io/wire/coops.hpp"
#include "mov/io/wire/coops_catalog.hpp"
#include "mov/io/wire/ndbc.hpp"
#include "mov/io/wire/usgs.hpp"

namespace mov::fetch::catalog {

namespace {

namespace wc = io::wire::coops;
namespace wu = io::wire::usgs;
namespace wn = io::wire::ndbc;

std::unexpected<Error> cancelled() {
  return std::unexpected{Error{core::Cancelled{}}};
}

/// An io reader's result as a parse's.
template <class Page, class T, class Make>
ParseResult<Page> lifted(std::expected<io::Read<T>, io::Error> read,
                         Make make) {
  if (not read) {
    return std::unexpected{lift_io(std::move(read).error())};
  }
  return io::Read<SlotResult<Page>>{.value = make(std::move(read->value)),
                                    .warnings = std::move(read->warnings)};
}

std::uint32_t list_index(wc::StationList list) {
  const auto it = std::ranges::find(wc::every_station_list, list);
  return static_cast<std::uint32_t>(
      std::distance(wc::every_station_list.begin(), it));
}

/// A station list's records as its page.
ListPage page_of(wc::StationList list, std::vector<wc::StationRecord> records) {
  switch (list) {
    case wc::StationList::water_levels:
      return WaterLevelList{.records = std::move(records)};
    case wc::StationList::met:
      return MetList{.records = std::move(records)};
    case wc::StationList::air_gap:
    case wc::StationList::tide_predictions:
      break;
  }
  return AirGapList{.records = std::move(records)};
}

}  // namespace

// ---- CO-OPS lists -----------------------------------------------------------

std::expected<std::vector<ListUnit>, Error> CoopsListsSpec::initial(
    const Request& /*request*/, core::Time /*now*/) {
  return core::to_vector(
      wc::every_station_list | std::views::transform([](wc::StationList list) {
        return ListUnit{.list = list, .request = wc::station_list_target(list)};
      }));
}

UnitLabel CoopsListsSpec::label(const Request& /*request*/,
                                const Unit& unit) noexcept {
  return CatalogPart{.index = list_index(unit.list)};
}

bool CoopsListsSpec::has_data(const Part& part) {
  return std::visit(
      core::Overloaded{
          [](const PredictionList& p) { return not p.stations.empty(); },
          [](const auto& list) { return not list.records.empty(); }},
      part);
}

std::expected<io::Read<ListedStations>, Error> CoopsListsSpec::merge(
    const Request& request, std::vector<Part> parts,
    const core::StopToken& stop) {
  if (stop.stop_requested()) {
    return cancelled();
  }
  wc::CatalogLists lists;
  for (ListPage& part : parts) {
    std::visit(core::Overloaded{
                   [&](WaterLevelList& l) {
                     lists.water_levels = std::move(l.records);
                   },
                   [&](MetList& l) { lists.met = std::move(l.records); },
                   [&](AirGapList& l) { lists.air_gap = std::move(l.records); },
                   [&](PredictionList& l) {
                     lists.tide_predictions = std::move(l.stations);
                   }},
               part);
  }
  return wc::merge_station_lists(lists).transform(
      [&](std::vector<CoopsEntry> entries) {
        return ListedStations{.entries = std::move(entries),
                              .header = request.header};
      });
}

ParseResult<ListPage> CoopsListsSpec::parse(const Target& target,
                                            const Body& body,
                                            const io::ReadContext& ctx) {
  if (not body.success()) {
    return std::unexpected{coops::refusal_of(wc::Api::metadata, body)};
  }
  auto kind =
      wc::classify_body(wc::Api::metadata, body.text, body.content_type);
  if (auto* refusal = std::get_if<io::wire::ServiceError>(&kind)) {
    return std::unexpected{refused(std::move(*refusal))};
  }
  if (std::holds_alternative<io::wire::NoData>(kind)) {
    return io::Read<SlotResult<ListPage>>{.value = Absent{}, .warnings = {}};
  }
  if (target.list == wc::StationList::tide_predictions) {
    return lifted<ListPage>(
        wc::parse_prediction_stations(body.text, ctx),
        [](std::vector<wc::PredictionStation> stations) {
          return ListPage{PredictionList{.stations = std::move(stations)}};
        });
  }
  return lifted<ListPage>(wc::parse_stations(body.text, ctx),
                          [&](std::vector<wc::StationRecord> records) {
                            return page_of(target.list, std::move(records));
                          });
}

// ---- CO-OPS datums ----------------------------------------------------------

std::expected<DatumsRequest, Failure> CoopsBind::bind(
    const CoopsRequest& /*request*/, ListedStations listed) {
  return DatumsRequest{.entries = std::move(listed.entries),
                       .header = std::move(listed.header)};
}

std::expected<std::vector<DatumsUnit>, Error> CoopsDatumsSpec::initial(
    const Request& request, core::Time /*now*/) {
  coops::DatumStations stations;
  stations.stations = core::to_vector(
      request.entries | std::views::transform([](const CoopsEntry& entry) {
        return entry.station.id;
      }));
  return core::to_vector(coops::initial(stations) |
                         std::views::transform([](coops::DatumStation& u) {
                           io::wire::Composed spelled =
                               wc::datums_target(u.station);
                           return DatumsUnit{.station = std::move(u),
                                             .request = std::move(spelled)};
                         }));
}

std::expected<io::Read<io::CoopsCatalog>, Error> CoopsDatumsSpec::merge(
    Request request, const std::vector<Part>& parts,
    const core::StopToken& stop) {
  if (stop.stop_requested()) {
    return cancelled();
  }
  // The identity is the listed stations without datums; each page combines
  // its station's (with_datums).
  std::vector<CoopsEntry> entries = std::move(request.entries);
  for (const Part& part : parts) {
    if (part.index < entries.size()) {
      entries[part.index] =
          wc::with_datums(std::move(entries[part.index]), part.datums);
    }
  }
  return catalog_of<core::provider::Coops>(
      request.header, io::Read<std::vector<CoopsEntry>>{
                          .value = std::move(entries), .warnings = {}});
}

ParseResult<DatumsPage> CoopsDatumsSpec::parse(const Target& target,
                                               const Body& body,
                                               const io::ReadContext& ctx) {
  if (not body.success()) {
    return std::unexpected{coops::refusal_of(wc::Api::metadata, body)};
  }
  auto kind =
      wc::classify_body(wc::Api::metadata, body.text, body.content_type);
  if (auto* refusal = std::get_if<io::wire::ServiceError>(&kind)) {
    return std::unexpected{refused(std::move(*refusal))};
  }
  if (std::holds_alternative<io::wire::NoData>(kind)) {
    // A station without datums, not a gap: it stays in the catalog.
    return io::Read<SlotResult<DatumsPage>>{
        .value = DatumsPage{.index = target.index, .datums = {}},
        .warnings = {}};
  }
  return lifted<DatumsPage>(
      wc::parse_datums(body.text, ctx), [&](wc::StationDatums datums) {
        return DatumsPage{.index = target.index, .datums = datums};
      });
}

// ---- USGS -------------------------------------------------------------------

std::expected<std::vector<UsgsCatalogSpec::Unit>, Error>
UsgsCatalogSpec::initial(const Request& /*request*/, core::Time /*now*/) {
  using Guard = PageGuard<io::wire::Verbatim, NoPosition>;
  return std::vector<Unit>{Unit{
      .plan =
          UsgsPageUnit{.page = {.guard = Guard::first(max_usgs_catalog_pages),
                                .link = std::nullopt}},
      .request = wu::catalog_target()}};
}

std::expected<std::vector<UsgsCatalogSpec::Unit>, Error> UsgsCatalogSpec::next(
    const Request& /*request*/, const Unit& unit,
    const UnitOutcome<Parsed>& outcome) {
  const auto* received = std::get_if<Received<Parsed>>(&outcome);
  if (received == nullptr) {
    return std::vector<Unit>{};
  }
  return usgs::spelled_successors(usgs::continue_chain<UsgsPageUnit>(
      unit.plan.page,
      usgs::summary_of<NoPosition>(received->first().paging,
                                   unit.plan.page.guard.taken(), {}),
      [](usgs::PageUnit<io::wire::Verbatim, NoPosition> next) {
        return UsgsPageUnit{.page = std::move(next)};
      }));
}

std::expected<io::Read<io::UsgsCatalog>, Error> UsgsCatalogSpec::merge(
    const Request& request, std::vector<Part> parts,
    const core::StopToken& stop) {
  if (stop.stop_requested()) {
    return cancelled();
  }
  std::vector<wu::SiteSeries> rows;
  rows.reserve(core::total_size(parts));
  std::ranges::move(parts | std::views::join, std::back_inserter(rows));
  return catalog_of<core::provider::Usgs>(request.header,
                                          group_sites(std::move(rows)));
}

ParseResult<wu::CatalogPage> UsgsCatalogSpec::parse(
    const Target& /*target*/, const Body& body, const io::ReadContext& ctx) {
  auto reply = wu::read_catalog(body.text, body.content_type, ctx);
  if (not reply) {
    return std::unexpected{lift_io(std::move(reply).error())};
  }
  return std::visit(
      core::Overloaded{
          [](io::Read<wu::CatalogPage>& page) -> ParseResult<wu::CatalogPage> {
            return io::Read<SlotResult<wu::CatalogPage>>{
                .value = std::move(page.value),
                .warnings = std::move(page.warnings)};
          },
          [](io::wire::ServiceError& e) -> ParseResult<wu::CatalogPage> {
            return std::unexpected{refused(std::move(e))};
          }},
      *reply);
}

namespace {

// Decision 45: a series with neither a first nor a last date has no period
// of record (on 2026-12-13, 1,139 series at 554 sites; those queried served
// no data), so the catalog leaves it out.
[[nodiscard]] bool has_period(const core::usgs::SeriesInfo& series) noexcept {
  return series.validity.first().has_value() or
         series.validity.last().has_value();
}

// The rows' series that have a period of record, moved out of the rows.
template <std::ranges::forward_range Rows>
[[nodiscard]] std::vector<core::usgs::SeriesInfo> dated_series(Rows&& rows) {
  return core::to_vector(std::forward<Rows>(rows) |
                         std::views::filter([](const wu::SiteSeries& row) {
                           return has_period(row.series);
                         }) |
                         std::views::transform([](wu::SiteSeries& row) {
                           return std::move(row.series);
                         }));
}

}  // namespace

io::Read<std::vector<UsgsEntry>> group_sites(std::vector<wu::SiteSeries> rows) {
  std::ranges::stable_sort(rows, {}, &wu::SiteSeries::station);
  std::vector<UsgsEntry> entries;
  std::size_t duplicate = 0;
  std::size_t undated = 0;
  std::size_t no_series = 0;
  // One run of rows per station. Only .series is moved out of a run; the
  // grouping reads .station.
  const auto same_station = [](const wu::SiteSeries& a,
                               const wu::SiteSeries& b) {
    return a.station == b.station;
  };
  for (auto site : rows | std::views::chunk_by(same_station)) {
    auto series = dated_series(site);
    undated += std::ranges::size(site) - series.size();
    const wu::SiteSeries& first = site.front();
    if (series.empty()) {
      ++no_series;
    } else if (auto set = core::usgs::SeriesSet::make(std::move(series))) {
      entries.push_back(UsgsEntry{.station =
                                      core::GaugeStation<core::provider::Usgs>{
                                          .id = first.station,
                                          .name = first.name,
                                          .location = first.location,
                                          .validity = {}},
                                  .caps = {.series = *std::move(set)}});
    } else {
      ++duplicate;
    }
  }
  std::vector<io::Warning> warnings;
  const auto count = [&warnings](io::WarningCode code, std::string_view subject,
                                 std::size_t n) {
    if (n > 0) {
      warnings.push_back(io::Warning{
          .code = code, .subject = std::string{subject}, .count = n});
    }
  };
  count(io::WarningCode::series_skipped, "no_period", undated);
  count(io::WarningCode::station_skipped, "no_series", no_series);
  count(io::WarningCode::station_skipped, "duplicate_series", duplicate);
  return io::Read<std::vector<UsgsEntry>>{.value = std::move(entries),
                                          .warnings = std::move(warnings)};
}

// ---- NDBC -------------------------------------------------------------------

bool serves_standard_met(const wn::StationRecord& record) noexcept {
  return not(record.feeds.dart == true and record.feeds.met == false);
}

std::expected<io::Read<io::NdbcCatalog>, Error> NdbcCatalogSpec::merge(
    const Request& request, std::vector<Part> parts,
    const core::StopToken& stop) {
  if (stop.stop_requested()) {
    return cancelled();
  }
  auto entries = core::to_vector(
      parts | std::views::join | std::views::filter(serves_standard_met) |
      std::views::transform([](wn::StationRecord& record) {
        return NdbcEntry{.station = std::move(record.station),
                         .caps = std::move(record.caps)};
      }));
  const std::size_t skipped = core::total_size(parts) - entries.size();
  std::vector<io::Warning> warnings;
  if (skipped > 0) {
    warnings.push_back(io::Warning{.code = io::WarningCode::station_skipped,
                                   .subject = "dart_only",
                                   .count = skipped});
  }
  return catalog_of<core::provider::Ndbc>(
      request.header,
      io::Read<std::vector<NdbcEntry>>{.value = std::move(entries),
                                       .warnings = std::move(warnings)});
}

ParseResult<std::vector<wn::StationRecord>> NdbcCatalogSpec::parse(
    const Target& /*target*/, const Body& body, const io::ReadContext& ctx) {
  return lifted<std::vector<wn::StationRecord>>(
      wn::read_active_stations(body.text, ctx),
      [](std::vector<wn::StationRecord> records) { return records; });
}

}  // namespace mov::fetch::catalog

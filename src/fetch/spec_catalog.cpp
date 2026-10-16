// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <iterator>
#include <memory>
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/overloaded.hpp"
#include "mov/core/provider/capabilities.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/station.hpp"
#include "mov/fetch/error.hpp"
#include "mov/fetch/paging.hpp"
#include "mov/fetch/plan/coops.hpp"
#include "mov/fetch/plan/usgs.hpp"
#include "mov/fetch/spec/catalog.hpp"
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

/// The one slot of a unit with data.
template <class Page>
Page only_slot(std::vector<SlotResult<Page>> slots) {
  for (auto& slot : slots) {
    if (auto* page = std::get_if<Page>(&slot)) {
      return std::move(*page);
    }
  }
  return Page{};
}

std::uint32_t list_index(wc::StationList list) {
  const auto it = std::ranges::find(wc::every_station_list, list);
  return static_cast<std::uint32_t>(
      std::distance(wc::every_station_list.begin(), it));
}

}  // namespace

// ---- CO-OPS lists -----------------------------------------------------------

std::expected<std::vector<ListUnit>, Error> CoopsListsSpec::initial(
    const Request& /*request*/, core::Time /*now*/) {
  std::vector<ListUnit> units;
  units.reserve(wc::every_station_list.size());
  for (const wc::StationList list : wc::every_station_list) {
    units.push_back(ListUnit{.list = list});
  }
  return units;
}

std::vector<ListTarget> CoopsListsSpec::targets(const Request& /*request*/,
                                                const Unit& unit) {
  return {ListTarget{.request = wc::station_list_target(unit.list),
                     .list = unit.list}};
}

UnitLabel CoopsListsSpec::label(const Request& /*request*/,
                                const Unit& unit) noexcept {
  return CatalogPart{.index = list_index(unit.list)};
}

std::expected<std::vector<ListUnit>, Error> CoopsListsSpec::next(
    const Request& /*request*/, const Unit& /*unit*/,
    const UnitOutcome<Parsed>& /*outcome*/) {
  return std::vector<ListUnit>{};
}

ListPage CoopsListsSpec::into_part(std::vector<SlotResult<Parsed>> slots) {
  for (auto& slot : slots) {
    if (auto* page = std::get_if<ListPage>(&slot)) {
      return std::move(*page);
    }
  }
  return ListPage{.list = wc::StationList::water_levels, .records = {}};
}

bool CoopsListsSpec::has_data(const Part& part) noexcept {
  if (const auto* stations =
          std::get_if<std::vector<wc::StationRecord>>(&part.records)) {
    return not stations->empty();
  }
  const auto* predictions =
      std::get_if<std::vector<wc::PredictionStation>>(&part.records);
  return predictions != nullptr and not predictions->empty();
}

std::expected<io::Read<ListedStations>, Error> CoopsListsSpec::merge(
    std::vector<Part> parts) {
  wc::CatalogLists lists;
  for (ListPage& part : parts) {
    std::visit(core::Overloaded{
                   [&](std::vector<wc::StationRecord>& records) {
                     auto& into = part.list == wc::StationList::met ? lists.met
                                  : part.list == wc::StationList::air_gap
                                      ? lists.air_gap
                                      : lists.water_levels;
                     into = std::move(records);
                   },
                   [&](std::vector<wc::PredictionStation>& stations) {
                     lists.tide_predictions = std::move(stations);
                   }},
               part.records);
  }
  return wc::merge_station_lists(lists).transform(
      [](std::vector<CoopsEntry> entries) {
        return ListedStations{.entries = std::move(entries)};
      });
}

ParseResult<ListPage> CoopsListsSpec::parse(const Target& target, Body body,
                                            const io::ReadContext& ctx) {
  auto kind =
      wc::classify_body(wc::Api::metadata, body.text, body.content_type);
  if (auto* refusal = std::get_if<io::wire::ServiceError>(&kind)) {
    return std::unexpected{refused(std::move(*refusal))};
  }
  if (std::holds_alternative<io::wire::NoData>(kind)) {
    return io::Read<SlotResult<ListPage>>{.value = Absent{}, .warnings = {}};
  }
  const auto page = [&](auto records) {
    return ListPage{.list = target.list, .records = std::move(records)};
  };
  if (target.list == wc::StationList::tide_predictions) {
    return lifted<ListPage>(wc::parse_prediction_stations(body.text, ctx),
                            page);
  }
  return lifted<ListPage>(wc::parse_stations(body.text, ctx), page);
}

// ---- CO-OPS datums ----------------------------------------------------------

std::expected<DatumsRequest, Failure> CoopsBind::bind(
    const CoopsRequest& /*request*/, ListedStations listed) {
  return DatumsRequest{.entries =
                           std::make_shared<const std::vector<CoopsEntry>>(
                               std::move(listed.entries))};
}

std::expected<std::vector<coops::DatumsUnit>, Error> CoopsDatumsSpec::initial(
    const Request& request, core::Time /*now*/) {
  coops::DatumsRequest stations;
  stations.stations.reserve(request.entries->size());
  for (const CoopsEntry& entry : *request.entries) {
    stations.stations.push_back(entry.station.id);
  }
  return coops::initial(stations);
}

std::vector<DatumsTarget> CoopsDatumsSpec::targets(const Request& request,
                                                   const Unit& unit) {
  return {DatumsTarget{.request = wc::datums_target(unit.station),
                       .index = unit.index,
                       .entries = request.entries}};
}

std::expected<std::vector<coops::DatumsUnit>, Error> CoopsDatumsSpec::next(
    const Request& /*request*/, const Unit& /*unit*/,
    const UnitOutcome<Parsed>& /*outcome*/) {
  return std::vector<coops::DatumsUnit>{};
}

DatumsPage CoopsDatumsSpec::into_part(std::vector<SlotResult<Parsed>> slots) {
  return only_slot(std::move(slots));
}

std::expected<io::Read<std::vector<CoopsEntry>>, Error> CoopsDatumsSpec::merge(
    std::vector<Part> parts) {
  if (parts.empty() or parts.front().entries == nullptr) {
    return std::unexpected{Error{NoData{}}};
  }
  std::vector<CoopsEntry> entries = *parts.front().entries;
  for (const Part& part : parts) {
    if (part.index < entries.size()) {
      entries[part.index] =
          wc::with_datums(std::move(entries[part.index]), part.datums);
    }
  }
  return io::Read<std::vector<CoopsEntry>>{.value = std::move(entries),
                                           .warnings = {}};
}

ParseResult<DatumsPage> CoopsDatumsSpec::parse(const Target& target, Body body,
                                               const io::ReadContext& ctx) {
  auto kind =
      wc::classify_body(wc::Api::metadata, body.text, body.content_type);
  if (auto* refusal = std::get_if<io::wire::ServiceError>(&kind)) {
    return std::unexpected{refused(std::move(*refusal))};
  }
  if (std::holds_alternative<io::wire::NoData>(kind)) {
    return io::Read<SlotResult<DatumsPage>>{.value = Absent{}, .warnings = {}};
  }
  return lifted<DatumsPage>(
      wc::parse_datums(body.text, ctx), [&](wc::StationDatums datums) {
        return DatumsPage{
            .index = target.index, .datums = datums, .entries = target.entries};
      });
}

// ---- USGS -------------------------------------------------------------------

std::expected<std::vector<UsgsUnit>, Error> UsgsCatalogSpec::initial(
    const Request& /*request*/, core::Time /*now*/) {
  using Guard = PageGuard<io::wire::Verbatim, NoPosition>;
  return std::vector<UsgsUnit>{
      UsgsUnit{.page = {.guard = Guard::first(max_usgs_catalog_pages),
                        .link = std::nullopt}}};
}

std::vector<UsgsTarget> UsgsCatalogSpec::targets(const Request& /*request*/,
                                                 const Unit& unit) {
  if (unit.page.link) {
    return {UsgsTarget{.request = *unit.page.link}};
  }
  return {UsgsTarget{.request = wu::catalog_target()}};
}

std::expected<std::vector<UsgsUnit>, Error> UsgsCatalogSpec::next(
    const Request& /*request*/, const Unit& unit,
    const UnitOutcome<Parsed>& outcome) {
  const auto* received = std::get_if<Received<Parsed>>(&outcome);
  if (received == nullptr) {
    return std::vector<UsgsUnit>{};
  }
  const auto& page = std::get<Parsed>(received->slots.front());
  return usgs::continue_chain<UsgsUnit>(
      unit.page,
      usgs::summary_of<NoPosition>(page.paging, unit.page.guard.taken(), {}),
      [](usgs::PageUnit<io::wire::Verbatim, NoPosition> next) {
        return UsgsUnit{.page = std::move(next)};
      });
}

std::vector<wu::SiteSeries> UsgsCatalogSpec::into_part(
    std::vector<SlotResult<Parsed>> slots) {
  std::vector<wu::SiteSeries> rows;
  for (auto& slot : slots) {
    if (auto* page = std::get_if<Parsed>(&slot)) {
      rows.insert(rows.end(), std::make_move_iterator(page->rows.begin()),
                  std::make_move_iterator(page->rows.end()));
    }
  }
  return rows;
}

std::expected<io::Read<std::vector<UsgsEntry>>, Error> UsgsCatalogSpec::merge(
    std::vector<Part> parts) {
  std::vector<wu::SiteSeries> rows;
  for (Part& part : parts) {
    rows.insert(rows.end(), std::make_move_iterator(part.begin()),
                std::make_move_iterator(part.end()));
  }
  return group_sites(std::move(rows));
}

ParseResult<wu::CatalogPage> UsgsCatalogSpec::parse(
    const Target& /*target*/, Body body, const io::ReadContext& ctx) {
  auto reply = wu::read_catalog(body.text, body.content_type, ctx);
  if (not reply) {
    return std::unexpected{lift_io(std::move(reply).error())};
  }
  if (auto* refusal = std::get_if<io::wire::ServiceError>(&*reply)) {
    return std::unexpected{refused(std::move(*refusal))};
  }
  auto& page = std::get<io::Read<wu::CatalogPage>>(*reply);
  return io::Read<SlotResult<wu::CatalogPage>>{
      .value = std::move(page.value), .warnings = std::move(page.warnings)};
}

io::Read<std::vector<UsgsEntry>> group_sites(std::vector<wu::SiteSeries> rows) {
  std::ranges::stable_sort(rows, {}, &wu::SiteSeries::station);
  std::vector<UsgsEntry> entries;
  std::size_t skipped = 0;
  for (auto first = rows.begin(); first != rows.end();) {
    const auto last = std::find_if(first, rows.end(), [&](const auto& row) {
      return not(row.station == first->station);
    });
    std::vector<core::usgs::SeriesInfo> series;
    for (auto it = first; it != last; ++it) {
      series.push_back(std::move(it->series));
    }
    auto set = core::usgs::SeriesSet::make(std::move(series));
    if (set) {
      entries.push_back(UsgsEntry{.station =
                                      core::GaugeStation<core::provider::Usgs>{
                                          .id = first->station,
                                          .name = first->name,
                                          .location = first->location,
                                          .validity = {}},
                                  .caps = {.series = *std::move(set)}});
    } else {
      ++skipped;
    }
    first = last;
  }
  std::vector<io::Warning> warnings;
  if (skipped > 0) {
    warnings.push_back(io::Warning{.code = io::WarningCode::station_skipped,
                                   .subject = "duplicate_series",
                                   .count = skipped});
  }
  return io::Read<std::vector<UsgsEntry>>{.value = std::move(entries),
                                          .warnings = std::move(warnings)};
}

// ---- NDBC -------------------------------------------------------------------

bool serves_standard_met(const wn::StationRecord& record) noexcept {
  return not(record.feeds.dart == true and record.feeds.met == false);
}

std::vector<NdbcTarget> NdbcCatalogSpec::targets(const Request& /*request*/,
                                                 const Unit& /*unit*/) {
  return {NdbcTarget{.request = wn::active_stations_target()}};
}

std::vector<wn::StationRecord> NdbcCatalogSpec::into_part(
    std::vector<SlotResult<Parsed>> slots) {
  return only_slot(std::move(slots));
}

std::expected<io::Read<std::vector<NdbcEntry>>, Error> NdbcCatalogSpec::merge(
    std::vector<Part> parts) {
  std::vector<NdbcEntry> entries;
  std::size_t skipped = 0;
  for (Part& part : parts) {
    for (wn::StationRecord& record : part) {
      if (not serves_standard_met(record)) {
        ++skipped;
        continue;
      }
      entries.push_back(NdbcEntry{.station = std::move(record.station),
                                  .caps = std::move(record.caps)});
    }
  }
  std::vector<io::Warning> warnings;
  if (skipped > 0) {
    warnings.push_back(io::Warning{.code = io::WarningCode::station_skipped,
                                   .subject = "dart_only",
                                   .count = skipped});
  }
  return io::Read<std::vector<NdbcEntry>>{.value = std::move(entries),
                                          .warnings = std::move(warnings)};
}

ParseResult<std::vector<wn::StationRecord>> NdbcCatalogSpec::parse(
    const Target& /*target*/, Body body, const io::ReadContext& ctx) {
  return lifted<std::vector<wn::StationRecord>>(
      wn::read_active_stations(body.text, ctx),
      [](std::vector<wn::StationRecord> records) { return records; });
}

}  // namespace mov::fetch::catalog

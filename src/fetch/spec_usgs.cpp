// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include <algorithm>
#include <cassert>
#include <chrono>
#include <cstddef>
#include <expected>
#include <optional>
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/cancelled.hpp"
#include "mov/core/daily_series.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/sample.hpp"
#include "mov/core/station.hpp"
#include "mov/core/stop_token.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/traverse.hpp"
#include "mov/core/units.hpp"
#include "mov/fetch/error.hpp"
#include "mov/fetch/paging.hpp"
#include "mov/fetch/part.hpp"
#include "mov/fetch/plan/usgs.hpp"
#include "mov/fetch/spec/finish.hpp"
#include "mov/fetch/spec/usgs.hpp"
#include "mov/fetch/spec/wire.hpp"
#include "mov/io/part.hpp"
#include "mov/io/read.hpp"
#include "mov/io/warning.hpp"
#include "mov/io/wire/usgs.hpp"

namespace mov::fetch::usgs {

namespace {

namespace cu = core::usgs;
namespace wu = io::wire::usgs;

/// A reply (a page, or the service's refusal) as a parse result.
template <class Page>
ParseResult<Page> to_parse_result(
    std::expected<wu::Reply<Page>, io::Error> reply) {
  if (not reply) {
    return std::unexpected{lift_io(std::move(reply).error())};
  }
  return std::visit(
      core::Overloaded{[](io::Read<Page>& r) -> ParseResult<Page> {
                         return io::Read<SlotResult<Page>>{
                             .value = std::move(r.value),
                             .warnings = std::move(r.warnings)};
                       },
                       [](io::wire::ServiceError& e) -> ParseResult<Page> {
                         return std::unexpected{refused(std::move(e))};
                       }},
      *reply);
}

template <class Page>
const Page* first_page(const UnitOutcome<Page>& outcome) {
  const auto* received = std::get_if<Received<Page>>(&outcome);
  return received == nullptr ? nullptr : &received->first();
}

/// The epochs' first pages, each with its composed request; a window the
/// API cannot spell (a year outside 0000-9999) is UnsupportedRange.
template <class PlanUnit, class Request, class Window>
std::expected<std::vector<Spelled<PlanUnit>>, Error> spell(
    const Request& request, std::vector<PlanUnit> units, Window window_of) {
  return core::traverse(
      units, [&](PlanUnit& u) -> std::expected<Spelled<PlanUnit>, Error> {
        auto composed = wu::data_target(epoch_of(request, u), window_of(u));
        if (not composed) {
          return std::unexpected{
              Error{UnsupportedRange{.range = window_of(u)}}};
        }
        return Spelled<PlanUnit>{.plan = std::move(u),
                                 .request = *std::move(composed)};
      });
}

}  // namespace

std::optional<Link> link_to_follow(const wu::NextPage& next, bool first_page) {
  return std::visit(
      core::Overloaded{
          [](const wu::NoNext&) -> std::optional<Link> { return std::nullopt; },
          [](const wu::Next& n) -> std::optional<Link> { return n.link; },
          [first_page](const wu::OffsetEcho& e) -> std::optional<Link> {
            if (first_page) {
              return e.link;
            }
            return std::nullopt;
          }},
      next);
}

// ---- stage 1 ----------------------------------------------------------------

io::wire::Composed first_series_target(const cu::Continuous& request) {
  return wu::resolve_target(request);
}
io::wire::Composed first_series_target(const cu::Daily& request) {
  return wu::resolve_target(request);
}
io::wire::Composed first_series_target(
    const core::StationId<core::provider::Usgs>& station) {
  return wu::site_series_target(station);
}

ParseResult<wu::SeriesPage> parse_series_page(const SeriesTarget& /*target*/,
                                              const Body& body,
                                              const io::ReadContext& ctx) {
  return to_parse_result(wu::read_series(body.text, body.content_type, ctx));
}

std::expected<io::Read<cu::SeriesSet>, Error> series_set_of(
    std::vector<cu::SeriesInfo> rows) {
  auto set = cu::SeriesSet::make(std::move(rows));
  if (not set) {
    return std::unexpected{Error{DuplicateSeries{.id = set.error().id}}};
  }
  return io::Read<cu::SeriesSet>{.value = *std::move(set), .warnings = {}};
}

// ---- stage 2: continuous ----------------------------------------------------

std::expected<std::vector<ContinuousSpec::Unit>, Error> ContinuousSpec::initial(
    const Request& request, core::Time /*now*/) {
  auto units = usgs::initial<Link>(request);
  if (not units) {
    return std::unexpected{std::move(units).error()};
  }
  return spell(request, *std::move(units),
               [](const ContinuousUnit<Link>& u) { return u.window; });
}

std::expected<std::vector<ContinuousSpec::Unit>, Error> ContinuousSpec::next(
    const Request& /*request*/, const Unit& unit,
    const UnitOutcome<Parsed>& outcome) {
  const Parsed* page = first_page(outcome);
  if (page == nullptr) {
    return std::vector<Unit>{};
  }
  const auto extent = page->extent();
  return spelled_successors(usgs::next(
      unit.plan,
      summary_of<core::Time>(
          page->paging, unit.plan.page.guard.taken(),
          extent ? std::optional{Extent<core::Time>{.first = extent->first(),
                                                    .last = extent->last()}}
                 : std::nullopt)));
}

io::Part ContinuousSpec::into_part(Received<Parsed> received) {
  io::Part part;
  // An empty part takes any one series.
  [[maybe_unused]] const auto inserted =
      part.insert(std::move(received).into_first().values);
  assert(inserted.has_value());
  return part;
}

bool ContinuousSpec::has_data(const Part& part) noexcept {
  return part_has_rows(part);
}

std::expected<io::Read<core::TimeSeries>, Error> ContinuousSpec::merge(
    const Request& /*request*/, std::vector<Part> parts,
    const core::StopToken& stop) {
  if (stop.stop_requested()) {
    return std::unexpected{Error{core::Cancelled{}}};
  }
  auto folded = fold_parts(std::move(parts));
  if (not folded) {
    return std::unexpected{std::move(folded).error()};
  }
  std::vector<core::TimeSeries> columns = columns_of(std::move(folded->value));
  if (columns.size() != 1) {
    // Every page of one request is one series: unreachable.
    return std::unexpected{Error{io::FormatError{
        .code = io::FormatErrc::inconsistent_metadata, .subject = "usgs"}}};
  }
  return io::Read<core::TimeSeries>{.value = std::move(columns.front()),
                                    .warnings = std::move(folded->warnings)};
}

ParseResult<wu::ContinuousPage> ContinuousSpec::parse(
    const Target& target, const Body& body, const io::ReadContext& ctx) {
  return to_parse_result(
      wu::read_continuous(body.text, body.content_type, target.epoch, ctx));
}

// ---- stage 2: daily ---------------------------------------------------------

std::expected<std::vector<DailySpec::Unit>, Error> DailySpec::initial(
    const Request& request, core::Time /*now*/) {
  return spell(request, usgs::initial<Link>(request),
               [](const DailyUnit<Link>& u) { return u.days; });
}

std::expected<std::vector<DailySpec::Unit>, Error> DailySpec::next(
    const Request& /*request*/, const Unit& unit,
    const UnitOutcome<Parsed>& outcome) {
  const Parsed* page = first_page(outcome);
  if (page == nullptr) {
    return std::vector<Unit>{};
  }
  // Daily pages have no time order: no extent, so only the count, empty
  // pages and repeated links bound the chain.
  return spelled_successors(usgs::next(
      unit.plan, summary_of<std::chrono::local_days>(
                     page->paging, unit.plan.page.guard.taken(), {})));
}

std::expected<io::Read<core::DailySeries>, Error> DailySpec::merge(
    const Request& /*request*/, std::vector<Part> parts,
    const core::StopToken& stop) {
  if (stop.stop_requested()) {
    return std::unexpected{Error{core::Cancelled{}}};
  }
  return merge_daily(std::move(parts));
}

ParseResult<wu::DailyPage> DailySpec::parse(const Target& target,
                                            const Body& body,
                                            const io::ReadContext& ctx) {
  return to_parse_result(
      wu::read_daily(body.text, body.content_type, target.epoch, ctx));
}

std::expected<io::Read<core::DailySeries>, Error> merge_daily(
    std::vector<core::DailySeries> parts) {
  if (parts.empty()) {
    return std::unexpected{Error{NoData{}}};
  }
  const core::DailySeries first = std::move(parts.front());
  parts.erase(parts.begin());
  return io::fold_daily(first, std::move(parts)).transform_error(lift_merge);
}

}  // namespace mov::fetch::usgs

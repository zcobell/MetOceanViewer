// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include <algorithm>
#include <chrono>
#include <expected>
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/cancelled.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/stop_token.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/traverse.hpp"
#include "mov/fetch/error.hpp"
#include "mov/fetch/plan/ndbc.hpp"
#include "mov/fetch/spec/finish.hpp"
#include "mov/fetch/spec/ndbc.hpp"
#include "mov/fetch/spec/wire.hpp"
#include "mov/io/part.hpp"
#include "mov/io/read.hpp"
#include "mov/io/wire/ndbc.hpp"

namespace mov::fetch::ndbc {

namespace {

namespace wn = io::wire::ndbc;

}  // namespace

wn::File file_of(const Source& source) {
  return std::visit(
      core::Overloaded{
          [](const Historical& h) -> wn::File {
            return wn::Historical{.year = h.year};
          },
          [](const HistoricalLastYear& h) -> wn::File {
            return wn::Historical{.year = h.year};
          },
          [](const Monthly& m) -> wn::File {
            return wn::Monthly{.month = m.year / m.month,
                               .spelling = wn::MonthSpelling::letter};
          },
          [](const MonthlyDecimal& m) -> wn::File {
            return wn::Monthly{.month = m.year / month_of(m.month),
                               .spelling = wn::MonthSpelling::decimal};
          },
          [](const MonthlyLatest& m) -> wn::File {
            return wn::LatestMonth{.month = m.month};
          },
          [](const Realtime&) -> wn::File { return wn::Realtime{}; }},
      source);
}

std::expected<std::vector<FileTarget>, Error> spell(
    const core::ndbc::StdMet& request, const std::vector<Source>& sources) {
  return core::traverse(
      sources, [&request](const Source& s) -> std::expected<FileTarget, Error> {
        const core::TimeRange holds = extent(request, s);
        auto composed = wn::file_target(request.station, file_of(s));
        if (not composed) {
          return std::unexpected{Error{UnsupportedRange{.range = holds}}};
        }
        return FileTarget{
            .request = *std::move(composed), .source = s, .extent = holds};
      });
}

std::expected<std::vector<FileTarget>, Error> StdMetSpec::initial(
    const Request& request, core::Time now) {
  auto sources = ndbc::initial(request, now);
  if (not sources) {
    return std::unexpected{std::move(sources).error()};
  }
  return spell(request, *sources);
}

std::expected<std::vector<FileTarget>, Error> StdMetSpec::next(
    const Request& request, const Unit& unit,
    const UnitOutcome<Parsed>& outcome) {
  if (std::holds_alternative<Absent>(outcome)) {
    return spell(request, fallback(request, unit.source));
  }
  return std::vector<FileTarget>{};
}

bool StdMetSpec::has_data(const Part& part) noexcept {
  return part_has_rows(part);
}

std::expected<io::Read<io::Part>, Error> StdMetSpec::merge(
    const Request& /*request*/, std::vector<Part> parts,
    const core::StopToken& stop) {
  if (stop.stop_requested()) {
    return std::unexpected{Error{core::Cancelled{}}};
  }
  return fold_parts(std::move(parts));
}

ParseResult<io::Part> StdMetSpec::parse(const Target& target, const Body& body,
                                        const io::ReadContext& ctx) {
  auto reply = wn::read_stdmet(body.bytes(), body.content_type,
                               kind(target.source), ctx);
  if (not reply) {
    return std::unexpected{lift_io(std::move(reply).error())};
  }
  return std::visit(
      core::Overloaded{[&](io::Read<io::Part>& r) -> ParseResult<io::Part> {
                         return io::Read<SlotResult<io::Part>>{
                             .value =
                                 io::clip(std::move(r.value), target.extent),
                             .warnings = std::move(r.warnings)};
                       },
                       [](io::wire::ServiceError& e) -> ParseResult<io::Part> {
                         return std::unexpected{refused(std::move(e))};
                       }},
      *reply);
}

}  // namespace mov::fetch::ndbc

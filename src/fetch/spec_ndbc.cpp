// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include <algorithm>
#include <chrono>
#include <expected>
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/overloaded.hpp"
#include "mov/core/timeseries.hpp"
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

std::expected<std::vector<Source>, Error> StdMetSpec::initial(
    const Request& request, core::Time now) {
  auto units = ndbc::initial(request, now);
  if (not units) {
    return units;
  }
  const bool nameable = std::ranges::all_of(*units, [&](const Source& s) {
    return wn::file_target(request.station, file_of(s)).has_value();
  });
  if (not nameable) {
    return std::unexpected{Error{UnsupportedRange{.range = request.range}}};
  }
  return units;
}

std::vector<FileTarget> StdMetSpec::targets(const Request& request,
                                            const Unit& unit) {
  auto composed = wn::file_target(request.station, file_of(unit));
  if (not composed) {
    return {};  // refused at start (initial); fallbacks keep the year
  }
  return {FileTarget{.request = *std::move(composed),
                     .source = unit,
                     .extent = extent(request, unit)}};
}

std::expected<std::vector<Source>, Error> StdMetSpec::next(
    const Request& request, const Unit& unit,
    const UnitOutcome<Parsed>& outcome) {
  if (std::holds_alternative<Absent>(outcome)) {
    return fallback(request, unit);
  }
  return std::vector<Source>{};
}

io::Part StdMetSpec::into_part(std::vector<SlotResult<Parsed>> slots) {
  return parts_of(std::move(slots));
}

bool StdMetSpec::has_data(const Part& part) noexcept {
  return part_has_rows(part);
}

std::expected<io::Read<std::vector<core::TimeSeries>>, Error> StdMetSpec::merge(
    std::vector<Part> parts) {
  auto folded = fold_parts(std::move(parts));
  if (not folded) {
    return std::unexpected{std::move(folded).error()};
  }
  return io::Read<std::vector<core::TimeSeries>>{
      .value = columns_of(std::move(folded->value)),
      .warnings = std::move(folded->warnings)};
}

ParseResult<io::Part> StdMetSpec::parse(const Target& target, Body body,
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

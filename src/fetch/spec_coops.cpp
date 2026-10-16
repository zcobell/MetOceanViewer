// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include <algorithm>
#include <expected>
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/overloaded.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/fetch/error.hpp"
#include "mov/fetch/part.hpp"
#include "mov/fetch/plan/coops.hpp"
#include "mov/fetch/spec/coops.hpp"
#include "mov/fetch/spec/finish.hpp"
#include "mov/fetch/spec/wire.hpp"
#include "mov/io/part.hpp"
#include "mov/io/read.hpp"
#include "mov/io/wire/coops.hpp"

namespace mov::fetch::coops {

namespace {

namespace wc = io::wire::coops;
using core::Quantity;

std::vector<DataTarget> to_targets(wc::WindowTargets targets) {
  return std::visit(
      core::Overloaded{[](wc::SingleTarget& s) {
                         return std::vector<DataTarget>{
                             DataTarget{.request = std::move(s.target),
                                        .series = s.series}};
                       },
                       [](wc::PairTargets& p) {
                         return std::vector<DataTarget>{
                             DataTarget{.request = std::move(p.observed),
                                        .series = p.pair.observed()},
                             DataTarget{.request = std::move(p.predicted),
                                        .series = p.pair.predicted()}};
                       }},
      targets);
}

}  // namespace

std::expected<std::vector<Unit>, Error> DataSpec::initial(
    const Request& request, core::Time /*now*/) {
  auto units = coops::initial(request);
  if (not units) {
    return units;
  }
  // Every window's request must be spellable before anything is sent.
  const bool spellable = std::ranges::all_of(*units, [&](const Unit& u) {
    return wc::targets(request.station, request.product, u.window).has_value();
  });
  if (not spellable) {
    return std::unexpected{Error{UnsupportedRange{.range = request.range}}};
  }
  return units;
}

std::vector<DataTarget> DataSpec::targets(const Request& request,
                                          const Unit& unit) {
  auto targets = wc::targets(request.station, request.product, unit.window);
  if (not targets) {
    return {};  // refused at start (initial): unreachable
  }
  return to_targets(*std::move(targets));
}

std::expected<std::vector<Unit>, Error> DataSpec::next(
    const Request& /*request*/, const Unit& /*unit*/,
    const UnitOutcome<Parsed>& /*outcome*/) {
  return std::vector<Unit>{};
}

io::Part DataSpec::into_part(std::vector<SlotResult<Parsed>> slots) {
  return parts_of(std::move(slots));
}

bool DataSpec::has_data(const Part& part) noexcept {
  return part_has_rows(part);
}

std::expected<io::Read<Result>, Error> DataSpec::merge(
    std::vector<Part> parts) {
  auto folded = fold_parts(std::move(parts));
  if (not folded) {
    return std::unexpected{std::move(folded).error()};
  }
  io::Part::Columns columns = std::move(folded->value).into_columns();
  auto warnings = std::move(folded->warnings);
  const auto take = [&](Quantity q) {
    const auto it = columns.find(io::ColumnKey{.quantity = q});
    core::TimeSeries s = std::move(it->second);
    columns.erase(it);
    return s;
  };
  const auto has = [&](Quantity q) {
    return columns.contains(io::ColumnKey{.quantity = q});
  };
  const auto read = [&](Result r) {
    return io::Read<Result>{.value = std::move(r),
                            .warnings = std::move(warnings)};
  };
  if (columns.size() == 1) {
    return read(Result{std::move(columns.begin()->second)});
  }
  if (columns.size() == 2 and has(Quantity::water_level) and
      has(Quantity::water_level_prediction)) {
    core::TimeSeries observed = take(Quantity::water_level);
    return read(Result{
        core::ObsVsPred{.observed = std::move(observed),
                        .predicted = take(Quantity::water_level_prediction)}});
  }
  if (columns.size() == 3 and has(Quantity::wind_speed) and
      has(Quantity::wind_direction) and has(Quantity::wind_gust)) {
    core::TimeSeries speed = take(Quantity::wind_speed);
    core::TimeSeries direction = take(Quantity::wind_direction);
    return read(Result{WindSeries{.speed = std::move(speed),
                                  .direction = std::move(direction),
                                  .gust = take(Quantity::wind_gust)}});
  }
  return std::unexpected{Error{io::FormatError{
      .code = io::FormatErrc::inconsistent_metadata, .subject = "coops"}}};
}

ParseResult<io::Part> DataSpec::parse(const Target& target, Body body,
                                      const io::ReadContext& ctx) {
  auto reply = wc::read_data(body.text, body.content_type, target.series, ctx);
  if (not reply) {
    return std::unexpected{lift_io(std::move(reply).error())};
  }
  return std::visit(
      core::Overloaded{[](io::Read<io::Part>& r) -> ParseResult<io::Part> {
                         return io::Read<SlotResult<io::Part>>{
                             .value = std::move(r.value),
                             .warnings = std::move(r.warnings)};
                       },
                       [](io::wire::NoData) -> ParseResult<io::Part> {
                         return io::Read<SlotResult<io::Part>>{
                             .value = Absent{}, .warnings = {}};
                       },
                       [](io::wire::ServiceError& e) -> ParseResult<io::Part> {
                         return std::unexpected{refused(std::move(e))};
                       }},
      *reply);
}

}  // namespace mov::fetch::coops

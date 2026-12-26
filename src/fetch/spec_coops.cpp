// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include <expected>
#include <optional>
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/cancelled.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/provider/coops.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/stop_token.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/traverse.hpp"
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
using Columns = io::Part::Columns;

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

std::unexpected<Error> inconsistent() {
  return std::unexpected{Error{io::FormatError{
      .code = io::FormatErrc::inconsistent_metadata, .subject = "coops"}}};
}

/// The column of `q`, moved out, if the part has it.
std::optional<core::TimeSeries> take(Columns& columns, Quantity q) {
  const auto it = columns.find(io::ColumnKey{.quantity = q});
  if (it == columns.end()) {
    return std::nullopt;
  }
  core::TimeSeries s = std::move(it->second);
  columns.erase(it);
  return s;
}

std::expected<Result, Error> one_series(Columns columns) {
  if (columns.size() != 1) {
    return inconsistent();
  }
  return Result{std::move(columns.begin()->second)};
}

std::expected<Result, Error> pair(Columns columns) {
  auto observed = take(columns, Quantity::water_level);
  auto predicted = take(columns, Quantity::water_level_prediction);
  if (not columns.empty()) {
    return inconsistent();
  }
  if (observed and predicted) {
    return Result{core::ObsVsPred{.observed = *std::move(observed),
                                  .predicted = *std::move(predicted)}};
  }
  if (observed) {
    return Result{PartialPair{.present = *std::move(observed),
                              .missing = PairHalf::predicted}};
  }
  if (predicted) {
    return Result{PartialPair{.present = *std::move(predicted),
                              .missing = PairHalf::observed}};
  }
  return inconsistent();
}

std::expected<Result, Error> wind(Columns columns) {
  auto speed = take(columns, Quantity::wind_speed);
  auto direction = take(columns, Quantity::wind_direction);
  auto gust = take(columns, Quantity::wind_gust);
  if (not speed or not direction or not gust or not columns.empty()) {
    return inconsistent();
  }
  return Result{WindSeries{.speed = *std::move(speed),
                           .direction = *std::move(direction),
                           .gust = *std::move(gust)}};
}

}  // namespace

std::expected<std::vector<SpelledWindow>, Error> DataSpec::initial(
    const Request& request, core::Time /*now*/) {
  auto windows = coops::initial(request);
  if (not windows) {
    return std::unexpected{std::move(windows).error()};
  }
  // Every window's request is spelled before anything is sent.
  return core::traverse(
      *windows,
      [&request](const coops::Unit& w) -> std::expected<SpelledWindow, Error> {
        auto spelled = wc::targets(request.station, request.product, w.window);
        if (not spelled) {
          return std::unexpected{
              Error{UnsupportedRange{.range = request.range}}};
        }
        return SpelledWindow{.window = w,
                             .targets = to_targets(*std::move(spelled))};
      });
}

std::expected<std::vector<SpelledWindow>, Error> DataSpec::next(
    const Request& /*request*/, const Unit& /*unit*/,
    const UnitOutcome<Parsed>& /*outcome*/) {
  return std::vector<SpelledWindow>{};
}

io::Part DataSpec::into_part(Received<Parsed> received) {
  return parts_of(std::move(received).into_slot_results());
}

bool DataSpec::has_data(const Part& part) noexcept {
  return part_has_rows(part);
}

std::expected<io::Read<Result>, Error> DataSpec::merge(
    const Request& request, std::vector<Part> parts,
    const core::StopToken& stop) {
  if (stop.stop_requested()) {
    return std::unexpected{Error{core::Cancelled{}}};
  }
  auto folded = fold_parts(std::move(parts));
  if (not folded) {
    return std::unexpected{std::move(folded).error()};
  }
  Columns columns = std::move(folded->value).into_columns();
  std::expected<Result, Error> shaped = inconsistent();
  switch (core::coops::shape(request.product)) {
    case core::coops::Shape::series:
      shaped = one_series(std::move(columns));
      break;
    case core::coops::Shape::observed_vs_predicted:
      shaped = pair(std::move(columns));
      break;
    case core::coops::Shape::wind:
      shaped = wind(std::move(columns));
      break;
  }
  if (not shaped) {
    return std::unexpected{std::move(shaped).error()};
  }
  return io::Read<Result>{.value = *std::move(shaped),
                          .warnings = std::move(folded->warnings)};
}

Error refusal_of(wc::Api api, const Body& body) {
  if (auto refusal = wc::read_refusal(api, body.text, body.content_type)) {
    return refused(*std::move(refusal));
  }
  return Error{HttpError{.status = body.status, .origin = wc::origin_of(api)}};
}

ParseResult<io::Part> DataSpec::parse(const Target& target, const Body& body,
                                      const io::ReadContext& ctx) {
  if (not body.success()) {
    return std::unexpected{refusal_of(wc::Api::data, body)};
  }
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

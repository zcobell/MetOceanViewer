// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// The NDBC standard-met stage (docs/providers-design.md §5.2, §4.10): one
// unit per file in precedence order, a 404 falling back to the next
// spelling or source, each file's rows clipped to what the request asked of
// it, folded with the earlier (quality-controlled) file winning.

#include <expected>
#include <vector>

#include "mov/core/provider/ndbc.hpp"
#include "mov/core/stop_token.hpp"
#include "mov/core/time.hpp"
#include "mov/fetch/error.hpp"
#include "mov/fetch/plan/ndbc.hpp"
#include "mov/fetch/spec/wire.hpp"
#include "mov/fetch/steps.hpp"
#include "mov/io/part.hpp"
#include "mov/io/read.hpp"
#include "mov/io/read_limits.hpp"
#include "mov/io/wire/ndbc.hpp"
#include "mov/io/wire/origin.hpp"

namespace mov::fetch::ndbc {

/// io's file of a fetch source (§4.10, P4's sync item): Historical and
/// HistoricalLastYear are `h{yyyy}`, Monthly the letter spelling,
/// MonthlyDecimal the decimal one, MonthlyLatest the latest month,
/// Realtime realtime2.
[[nodiscard]] io::wire::ndbc::File file_of(const Source& source);

/// One file, the unit and its one exchange: its request (spelled when the
/// unit was planned, fallbacks included), its source (the file kind, the
/// fallback) and the part of the request it may hold (extent()), to which
/// its rows are clipped: a year's file holds the whole year, the latest
/// month's file has no year in its name (§5.7).
struct FileTarget {
  io::wire::Composed request;
  Source source;
  core::TimeRange extent;
  friend bool operator==(const FileTarget&, const FileTarget&) = default;
};

/// The units of `sources`, each spelled: a file that cannot be named (a
/// year outside 0000-9999) is UnsupportedRange with its extent.
[[nodiscard]] std::expected<std::vector<FileTarget>, Error> spell(
    const core::ndbc::StdMet& request, const std::vector<Source>& sources);

/// The standard-met stage; its value is the station's columns keyed by
/// quantity (an io::Part: every column the files' headers name, all-Missing
/// ones included).
struct StdMetSpec {
  using Request = core::ndbc::StdMet;
  using Unit = FileTarget;
  using Target = FileTarget;
  using Parsed = io::Part;
  using Part = io::Part;
  using Value = io::Part;

  /// ndbc::initial, each source spelled.
  [[nodiscard]] static std::expected<std::vector<Unit>, Error> initial(
      const Request& request, core::Time now);
  [[nodiscard]] static std::vector<Target> targets(const Request& /*request*/,
                                                   const Unit& unit) {
    return {unit};
  }
  [[nodiscard]] static Origin origin(const Target& /*target*/) noexcept {
    return Origin::ndbc;
  }
  [[nodiscard]] static UnitLabel label(const Request& /*request*/,
                                       const Unit& unit) {
    return ndbc::label(unit.source);
  }
  /// An absent file (404) falls back (ndbc::fallback, each spelled); a
  /// file with data has no successor.
  [[nodiscard]] static std::expected<std::vector<Unit>, Error> next(
      const Request& request, const Unit& unit,
      const UnitOutcome<Parsed>& outcome);
  [[nodiscard]] static Part into_part(Received<Parsed> received) {
    return std::move(received).into_first();
  }
  [[nodiscard]] static bool has_data(const Part& part) noexcept;
  [[nodiscard]] static std::expected<io::Read<Value>, Error> merge(
      const Request& request, std::vector<Part> parts,
      const core::StopToken& stop);

  [[nodiscard]] static WireRequest wire(const Target& target) {
    return WireRequest{.target = target.request};
  }
  /// read_stdmet (gzip by magic, the size cap, the markup sniff), then the
  /// rows clipped to the target's extent.
  [[nodiscard]] static ParseResult<Parsed> parse(const Target& target,
                                                 const Body& body,
                                                 const io::ReadContext& ctx);
};
static_assert(WireSpec<StdMetSpec>);

}  // namespace mov::fetch::ndbc

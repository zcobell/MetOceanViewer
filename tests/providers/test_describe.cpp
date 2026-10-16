// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// describe() (docs/providers-design.md §6.9): every error, label and warning
// as English text, server text escaped.

#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <string>
#include <system_error>
#include <vector>

#include "mov/core/provider/usgs.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/time.hpp"
#include "mov/core/units.hpp"
#include "mov/core/windows.hpp"
#include "mov/fetch/error.hpp"
#include "mov/io/error.hpp"
#include "mov/io/part.hpp"
#include "mov/io/warning.hpp"
#include "mov/io/wire/service.hpp"
#include "mov/providers/describe.hpp"

namespace {

namespace f = mov::fetch;
namespace io = mov::io;
namespace core = mov::core;
using mov::providers::describe;
using mov::providers::escape_server_text;
using std::chrono::year;

core::Time t0() {
  return core::Time{std::chrono::sys_days{year{2026} / 10 / 1}};
}

core::TimeRange day_range() {
  return *core::TimeRange::make(t0(), t0() + std::chrono::hours{24});
}

bool contains(const std::string& text, std::string_view part) {
  return text.find(part) != std::string::npos;
}

}  // namespace

TEST_CASE("server text is escaped, control bytes as \\xNN",
          "[providers][describe]") {
  CHECK(escape_server_text("a\x1b[31mb\n\x7f") == "a\\x1B[31mb\\x0A\\x7F");
  CHECK(escape_server_text("Pensacola, FL \xC3\xA9") ==
        "Pensacola, FL \xC3\xA9");
  const auto e = io::wire::ServiceError::make(io::wire::Origin::coops_data,
                                              io::wire::ServiceErrc::unknown,
                                              "bad\x07thing");
  CHECK(contains(describe(f::Error{e}), "bad\\x07thing"));
}

TEST_CASE("every fetch error has a description", "[providers][describe]") {
  const io::ColumnKey key{.quantity = core::Quantity::visibility};
  const std::vector<f::Error> errors{
      f::TransportError{.code = f::TransportErrc::inactivity_timeout,
                        .origin = f::Origin::usgs},
      f::TransportError{.code = f::TransportErrc::too_slow,
                        .origin = f::Origin::ndbc},
      f::TransportError{.code = f::TransportErrc::connection_refused,
                        .origin = f::Origin::github},
      f::TransportError{.code = f::TransportErrc::connection_closed,
                        .origin = f::Origin::coops_metadata},
      f::TransportError{.code = f::TransportErrc::host_not_found,
                        .origin = f::Origin::coops_data},
      f::TransportError{.code = f::TransportErrc::tls,
                        .origin = f::Origin::usgs},
      f::TransportError{.code = f::TransportErrc::redirect_refused,
                        .origin = f::Origin::usgs},
      f::TransportError{.code = f::TransportErrc::body_too_large,
                        .origin = f::Origin::usgs},
      f::TransportError{.code = f::TransportErrc::other,
                        .origin = f::Origin::usgs},
      f::HttpError{.status = 404, .origin = f::Origin::usgs},
      f::RateLimited{.origin = f::Origin::usgs,
                     .retry_after = std::chrono::seconds{300}},
      f::RateLimited{.origin = f::Origin::usgs, .retry_after = std::nullopt},
      io::wire::ServiceError::make(
          f::Origin::coops_data, io::wire::ServiceErrc::datum_unavailable, ""),
      io::wire::NoData{},
      f::AmbiguousSeries{.candidates = {}},
      f::WrongCollection{.requested = core::usgs::Collection::daily},
      f::WrongCollection{.requested = core::usgs::Collection::continuous},
      f::DeadlineExceeded{},
      f::Unalignable{.range = day_range()},
      f::UnsupportedRange{.range = day_range()},
      f::PagingError{.rule = f::PagingRule::outside_window, .page = 2},
      f::PagingError{.rule = f::PagingRule::link_repeated, .page = 2},
      f::DuplicateSeries{.id = *core::usgs::TimeSeriesId::make(
                             "66a4e3fb8abe42fcb0942b5c0fe98f68")},
      f::UnitWithoutExchanges{},
      f::UnitLimit{.max = 10},
      f::ClockOutOfRange{.time = t0()},
      io::UnitMismatch{.column = key,
                       .first = core::parse_unit("nmi"),
                       .other = std::nullopt},
      io::MetaMismatch{.column = key},
      io::FileError{.op = io::FileOp::rename,
                    .path = "/x/y",
                    .ec = std::make_error_code(std::errc::permission_denied)},
      io::ParseError::make(io::ParseErrc::bad_number, {.line = 3, .column = 4},
                           "x"),
      io::ParseError::make(io::ParseErrc::bad_gzip, {.line = 1}, "corrupt"),
      io::NcError{.status = io::LibraryStatus{.code = -51},
                  .op = io::NcOp::get_var,
                  .object = "v",
                  .file = "a.nc"},
      io::NcError{.status = io::WrapperFault::closed,
                  .op = io::NcOp::free_string,
                  .object = "",
                  .file = "a.nc"},
      io::FormatError{.code = io::FormatErrc::wrong_provider,
                      .subject = "usgs"},
      io::FormatError{.code = io::FormatErrc::future_dated, .subject = ""},
      core::Cancelled{}};
  for (const auto& e : errors) {
    CHECK(not describe(e).empty());
  }
  CHECK(contains(describe(errors[9]), "HTTP status 404"));
  CHECK(contains(describe(io::Error{io::FormatError{
                     .code = io::FormatErrc::refused_link, .subject = "s"}}),
                 "refused link: s"));
}

TEST_CASE("labels and warnings are described", "[providers][describe]") {
  const std::vector<f::UnitLabel> labels{
      f::Window{.range = day_range()},
      f::DayWindow{.days = *core::DayRange::make(
                       std::chrono::local_days{year{2026} / 9 / 1},
                       std::chrono::local_days{year{2026} / 9 / 2})},
      f::Page{.window = day_range(), .index = 1},
      f::NdbcFile{f::HistoricalFile{.year = year{2019}}},
      f::NdbcFile{
          f::MonthlyFile{.year = year{2026}, .month = std::chrono::January}},
      f::NdbcFile{f::LatestMonthFile{.year = year{2026},
                                     .month = std::chrono::September}},
      f::NdbcFile{f::RealtimeFile{.year = year{2026}}},
      f::Resolution{.page = 0},
      f::CatalogPart{.index = 3}};
  for (const auto& l : labels) {
    CHECK(not describe(l).empty());
  }
  CHECK(describe(labels[0]) ==
        "window [2026-10-01T00:00:00Z, 2026-10-02T00:00:00Z)");
  CHECK(describe(labels[3]) == "NDBC year file 2019");

  const f::UnitLabel unit = labels[0];
  const std::vector<f::Warning> warnings{
      io::Warning{.code = io::WarningCode::station_skipped,
                  .subject = "id",
                  .count = 3},
      io::Warning{.code = io::WarningCode::times_reordered},
      f::FetchWarning{f::UnitFailed{.unit = unit, .error = f::NoData{}}},
      f::FetchWarning{f::ChainStopped{.unit = unit, .error = f::NoData{}}},
      f::FetchWarning{f::PartlyAbsent{.unit = unit, .slot = 1}},
      f::FetchWarning{f::Retried{.unit = unit, .attempts = 2}},
      f::FetchWarning{f::CooledDown{.origin = f::Origin::usgs,
                                    .for_ = std::chrono::milliseconds{1000}}},
      f::FetchWarning{f::FellBack{
          .from = f::MonthlyFile{.year = year{2026},
                                 .month = std::chrono::September},
          .to = f::LatestMonthFile{.year = year{2026},
                                   .month = std::chrono::September}}}};
  for (const auto& w : warnings) {
    CHECK(not describe(w).empty());
  }
  CHECK(describe(warnings[0]) == "station_skipped (id) x3");
  CHECK(describe(f::Failure{.error = f::NoData{}, .unit = unit}) ==
        "window [2026-10-01T00:00:00Z, 2026-10-02T00:00:00Z): no data for "
        "the request");
  CHECK(describe(f::Failure{.error = f::NoData{}, .unit = std::nullopt}) ==
        "no data for the request");
}

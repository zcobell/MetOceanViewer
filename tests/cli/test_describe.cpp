// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// describe() and render(): every error and warning of io and core as text,
// and the text made safe for a terminal.

#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <functional>
#include <set>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#include "mov/cli/command.hpp"
#include "mov/cli/describe.hpp"
#include "mov/cli/run.hpp"
#include "mov/cli/to_command.hpp"
#include "mov/core/hwm.hpp"
#include "mov/core/hwm_stats.hpp"
#include "mov/core/station_table.hpp"
#include "mov/fetch/error.hpp"
#include "mov/fetch/thrown.hpp"
#include "mov/io/error.hpp"
#include "mov/io/netcdf_library.hpp"
#include "mov/io/warning.hpp"

namespace {

using mov::cli::Diagnostic;
using mov::cli::Severity;
namespace cli_detail = mov::cli::detail;

/// Every enumerator of E (count<E>() of them, the last named to check the
/// count) has a non-empty text, and no two share one.
template <class E, class F>
void check_distinct(E last, F text_of) {
  REQUIRE(cli_detail::count<E>() == static_cast<std::size_t>(last) + 1);
  std::set<std::string_view> seen;
  for (std::size_t i = 0; i < cli_detail::count<E>(); ++i) {
    const std::string_view text = text_of(static_cast<E>(i));
    CAPTURE(i, text);
    CHECK(not text.empty());
    CHECK(seen.insert(text).second);
  }
}

}  // namespace

TEST_CASE("describe: every enumerator has its own token", "[cli][describe]") {
  using mov::cli::UsageErrc;
  using mov::io::FileOp;
  using mov::io::FormatErrc;
  using mov::io::NcOp;
  using mov::io::ParseErrc;
  // The phrases are fetch's (tests/fetch/test_describe.cpp).
  check_distinct(FileOp::remove, [](FileOp e) { return cli_detail::token(e); });
  check_distinct(ParseErrc::wrong_order,
                 [](ParseErrc e) { return cli_detail::token(e); });
  check_distinct(NcOp::free_string,
                 [](NcOp e) { return cli_detail::token(e); });
  check_distinct(FormatErrc::over_limit,
                 [](FormatErrc e) { return cli_detail::token(e); });
  // Usage errors have tokens; their text is composed around the subject
  // (the usage test case below covers every code).
  check_distinct(UsageErrc::needs_network,
                 [](UsageErrc e) { return cli_detail::token(e); });
}

TEST_CASE("describe: io errors", "[cli][describe]") {
  const std::filesystem::path file{"data/in.imeds"};

  const Diagnostic missing = mov::cli::describe(
      mov::io::Error{mov::io::FileError{
          .op = mov::io::FileOp::open,
          .path = "data/none.imeds",
          .ec = std::make_error_code(std::errc::no_such_file_or_directory)}},
      file);
  CHECK(missing.severity == Severity::error);
  CHECK(missing.code == "file.open");
  CHECK(missing.message.starts_with("cannot open 'data/none.imeds': "));

  const Diagnostic big = mov::cli::describe(
      mov::io::Error{mov::io::FileError{
          .op = mov::io::FileOp::size,
          .path = "huge",
          .ec = std::make_error_code(std::errc::file_too_large)}},
      file);
  CHECK(big.message == "'huge' is over the size limit");

  const Diagnostic parse = mov::cli::describe(
      mov::io::Error{mov::io::ParseError::make(
          mov::io::ParseErrc::bad_number, {.line = 7, .column = 4}, "2.6x")},
      file);
  CHECK(parse.code == "parse.bad_number");
  CHECK(parse.message ==
        "data/in.imeds: line 7, column 5: not a number: \"2.6x\"");

  const Diagnostic whole_line =
      mov::cli::describe(mov::io::Error{mov::io::ParseError::make(
                             mov::io::ParseErrc::empty_input, {.line = 1}, "")},
                         file);
  CHECK(whole_line.message == "data/in.imeds: line 1: the input is empty");

  const Diagnostic nc = mov::cli::describe(
      mov::io::Error{mov::io::NcError{.status = mov::io::LibraryStatus{-51},
                                      .op = mov::io::NcOp::open,
                                      .object = "",
                                      .file = "x.nc"}},
      file);
  CHECK(nc.code == "netcdf.open");
  // netCDF-C's own text for the status, then the number.
  CHECK(
      nc.message ==
      std::format("x.nc: netCDF error while opening: {} (netCDF-C status -51)",
                  mov::io::nc::status_text(-51)));
  CHECK(mov::io::nc::status_text(-51) != "Unknown Error");

  const Diagnostic fault =
      mov::cli::describe(mov::io::Error{mov::io::NcError{
                             .status = mov::io::WrapperFault::type_mismatch,
                             .op = mov::io::NcOp::get_var,
                             .object = "zeta",
                             .file = ""}},
                         file);
  CHECK(fault.message ==
        "data/in.imeds: netCDF error while reading the variable 'zeta': the "
        "variable has a type this reader cannot take");

  const Diagnostic format =
      mov::cli::describe(mov::io::Error{mov::io::FormatError{
                             .code = mov::io::FormatErrc::time_missing,
                             .subject = "time",
                             .station = 2,
                             .index = 9}},
                         file);
  CHECK(format.code == "format.time_missing");
  CHECK(format.message ==
        "data/in.imeds: a time is missing: time (station 2) (index 9)");

  const Diagnostic cancelled =
      mov::cli::describe(mov::io::Error{mov::io::Cancelled{}}, file);
  CHECK(cancelled.code == "cancelled");
  CHECK(cancelled.message == "data/in.imeds: interrupted");

  // fetch's sentence is the app's too; the CLI adds the option that fixes it.
  const Diagnostic cold = mov::cli::describe(
      mov::io::Error{mov::io::FormatError{
          .code = mov::io::FormatErrc::cold_start_required, .subject = "time"}},
      file);
  CHECK(cold.message ==
        "data/in.imeds: the times have no usable epoch: a cold start time is "
        "needed: time (give --cold-start)");
}

TEST_CASE("describe: warnings", "[cli][describe]") {
  const Diagnostic one = mov::cli::describe(
      mov::io::Warning{.code = mov::io::WarningCode::times_reordered,
                       .subject = "NOAA_1"},
      "a.imeds");
  CHECK(one.severity == Severity::warning);
  CHECK(one.code == "warning.times_reordered");
  CHECK(one.message == "a.imeds: rows out of time order were sorted: NOAA_1");
  const Diagnostic counted = mov::cli::describe(
      mov::io::Warning{.code = mov::io::WarningCode::rows_omitted,
                       .subject = "",
                       .count = 12},
      "");
  CHECK(counted.message == "missing and dry samples were left out (count 12)");
  CHECK(counted.count == 12);

  // The option that overrules the reader's choice is the CLI's to name.
  for (const auto code : {mov::io::WarningCode::station_axes_exchanged,
                          mov::io::WarningCode::station_axes_judged_exchanged,
                          mov::io::WarningCode::station_axes_uncertain}) {
    CHECK(mov::cli::describe(mov::io::Warning{.code = code}, "a.nc")
              .message.ends_with("(--station-axes overrules it)"));
  }
}

TEST_CASE("describe: HWM statistics errors", "[cli][describe]") {
  const std::filesystem::path file{"marks.csv"};
  CHECK(mov::cli::describe(
            mov::core::HwmStatsError{mov::core::NoWetMarks{.total = 4}}, file)
            .message == "marks.csv: all 4 marks are dry: no statistics");
  CHECK(
      mov::cli::describe(
          mov::core::HwmStatsError{mov::core::TooFewForFreeFit{.wet = 1}}, file)
          .code == "hwm.too_few_for_free_fit");
  CHECK(mov::cli::describe(
            mov::core::HwmStatsError{mov::core::DegenerateObserved{}}, file)
            .code == "hwm.degenerate_observed");
  CHECK(mov::cli::describe(
            mov::core::HwmStatsError{mov::core::NonFiniteMoments{}}, file)
            .code == "hwm.non_finite_moments");
}

TEST_CASE("describe: narrow core errors", "[cli][describe]") {
  using mov::core::SelectionError;
  const std::set<std::string_view> texts{
      mov::cli::describe(SelectionError::duplicate_index),
      mov::cli::describe(SelectionError::out_of_range),
      mov::cli::describe(SelectionError::selection_mismatch),
      mov::cli::describe(mov::core::ClassBreaksError::not_finite),
      mov::cli::describe(mov::core::ClassBreaksError::too_large),
      mov::cli::describe(mov::core::ClassBreaksError::not_strictly_increasing)};
  CHECK(texts.size() == 6);
}

TEST_CASE("describe: the station count an index must be below",
          "[cli][describe]") {
  CHECK(mov::cli::describe_station_count(3) ==
        "the file has 3 stations, 0 to 2");
  CHECK(mov::cli::describe_station_count(1) ==
        "the file has 1 station, index 0");
  // Not "0 to 0", which would name an index that does not exist.
  CHECK(mov::cli::describe_station_count(0) == "the file has no stations");
}

TEST_CASE("describe: usage errors point to the right help", "[cli][describe]") {
  using mov::cli::HelpTopic;
  using mov::cli::UsageErrc;
  using mov::cli::UsageError;
  const auto message = [](const UsageError& e) {
    return mov::cli::describe(e).message;
  };
  CHECK(message({.code = UsageErrc::missing_command}) ==
        "no command given (commands: convert, hwm-stats, fetch, stations) "
        "(see 'metocean-data --help')");
  CHECK(message({.code = UsageErrc::unknown_command, .subject = "tides"}) ==
        "unknown command 'tides' (commands: convert, hwm-stats, fetch, "
        "stations) (see 'metocean-data --help')");
  CHECK(message({.code = UsageErrc::unknown_option,
                 .subject = "--x",
                 .topic = HelpTopic::convert}) ==
        "unknown option '--x' (see 'metocean-data convert --help')");
  CHECK(message({.code = UsageErrc::extra_argument,
                 .subject = "b",
                 .topic = HelpTopic::convert}) ==
        "unexpected argument 'b' (see 'metocean-data convert --help')");
  CHECK(message({.code = UsageErrc::missing_value,
                 .subject = "--crs",
                 .topic = HelpTopic::convert}) ==
        "'--crs': this option needs a value (see 'metocean-data convert "
        "--help')");
  CHECK(message({.code = UsageErrc::unexpected_value,
                 .subject = "--quiet",
                 .topic = HelpTopic::convert}) ==
        "'--quiet': this option takes no value (see 'metocean-data convert "
        "--help')");
  CHECK(message({.code = UsageErrc::repeated_option,
                 .subject = "--crs",
                 .topic = HelpTopic::convert}) ==
        "'--crs': this option is given more than once (see 'metocean-data "
        "convert --help')");
  CHECK(message({.code = UsageErrc::missing_argument,
                 .subject = "--units",
                 .expected = "ft or m",
                 .topic = HelpTopic::hwm_stats}) ==
        "missing --units: ft or m (see 'metocean-data hwm-stats --help')");
  CHECK(message({.code = UsageErrc::bad_value,
                 .subject = "--units",
                 .expected = "ft or m",
                 .value = "yd",
                 .topic = HelpTopic::hwm_stats}) ==
        "invalid value 'yd' for --units: ft or m (see 'metocean-data "
        "hwm-stats --help')");
  CHECK(message({.code = UsageErrc::format_mismatch,
                 .subject = "-",
                 .expected = "why",
                 .topic = HelpTopic::convert}) ==
        "output '-': why (see 'metocean-data convert --help')");
  CHECK(message({.code = UsageErrc::not_applicable,
                 .subject = "--crs",
                 .expected = "the input is IMEDS",
                 .topic = HelpTopic::convert}) ==
        "--crs does not apply: the input is IMEDS (see 'metocean-data "
        "convert --help')");
  CHECK(message({.code = UsageErrc::legacy_option,
                 .subject = "-z",
                 .expected = "use --through-origin",
                 .topic = HelpTopic::hwm_stats}) ==
        "'-z' is a v4 option: use --through-origin (see 'metocean-data "
        "hwm-stats --help')");
}

TEST_CASE("printable escapes what a terminal would act on", "[cli][describe]") {
  CHECK(mov::cli::printable("plain") == "plain");
  // U+00E9 and U+2248: well-formed UTF-8 is kept.
  CHECK(mov::cli::printable("\xC3\xA9 \xE2\x89\x88") ==
        "\xC3\xA9 \xE2\x89\x88");
  CHECK(mov::cli::printable("a\nb\x1B[31m") == "a\\x0Ab\\x1B[31m");
  CHECK(mov::cli::printable("bad\xFF\xC3") == "bad\\xFF\\xC3");
  CHECK(mov::cli::printable(std::string_view{"nul\0x", 5}) == "nul\\x00x");
  CHECK(mov::cli::printable("del\x7F") == "del\\x7F");
  // C1 controls: U+009B is a CSI, as ESC [ is (fetch::printable).
  CHECK(mov::cli::printable("\xC2\x9B"
                            "31m") == "\\u{009B}31m");
  CHECK(mov::cli::printable("\xC2\x80") == "\\u{0080}");
  CHECK(mov::cli::printable("\xC2\xA0") == "\xC2\xA0");  // NBSP is shown
  // Bidirectional overrides and isolates reorder what follows.
  CHECK(mov::cli::printable("a\xE2\x80\xAE"
                            "b") == "a\\u{202E}b");
  CHECK(mov::cli::printable("\xE2\x80\xAA") == "\\u{202A}");
  CHECK(mov::cli::printable("\xE2\x81\xA6\xE2\x81\xA9") ==
        "\\u{2066}\\u{2069}");
  CHECK(mov::cli::printable("\xE2\x80\xA9") ==
        "\xE2\x80\xA9");  // U+2029 is shown
  // A backslash is doubled, so text cannot forge an escape.
  CHECK(mov::cli::printable("a\\x1B") == "a\\\\x1B");
  CHECK(mov::cli::printable_path(std::filesystem::path{"dir"} / "f.nc") ==
        "dir/f.nc");
}

TEST_CASE("render: text and JSON lines", "[cli][describe]") {
  const Diagnostic d{.severity = Severity::warning,
                     .code = "warning.empty_station",
                     .message = R"(a "quoted" \ name)",
                     .subject = "s",
                     .count = 2};
  CHECK(mov::cli::render(d, mov::cli::DiagnosticsFormat::text) ==
        "metocean-data: warning: a \"quoted\" \\ name\n");
  CHECK(mov::cli::render(d, mov::cli::DiagnosticsFormat::json) ==
        "{\"severity\":\"warning\",\"code\":\"warning.empty_station\","
        "\"message\":\"a \\\"quoted\\\" \\\\ name\",\"subject\":\"s\","
        "\"count\":2}\n");
}

TEST_CASE("Reporter: quiet drops warnings, never errors", "[cli][describe]") {
  std::string err;
  const std::function<void(std::string_view)> sink =
      [&](std::string_view text) { err += text; };
  const mov::cli::Reporter quiet{{.format = mov::cli::DiagnosticsFormat::text,
                                  .verbosity = mov::cli::Verbosity::quiet},
                                 sink};
  quiet.report({.severity = Severity::warning, .code = "w", .message = "w"});
  CHECK(err.empty());
  quiet.report({.severity = Severity::error, .code = "e", .message = "boom"});
  CHECK(err == "metocean-data: error: boom\n");
}

TEST_CASE("thrown_diagnostic: out of memory, or a bug", "[cli][describe]") {
  using mov::fetch::Thrown;
  CHECK(mov::cli::thrown_diagnostic(Thrown::out_of_memory).code ==
        "out_of_memory");
  CHECK(mov::cli::thrown_diagnostic(Thrown::other).code == "internal");
  CHECK(mov::cli::thrown_diagnostic(Thrown::other).severity == Severity::error);
  CHECK(mov::cli::thrown_diagnostic(Thrown::out_of_memory).severity ==
        Severity::error);
}

TEST_CASE("describe: fetch warnings have their tokens", "[cli][describe]") {
  namespace fetch = mov::fetch;
  const fetch::UnitLabel unit = fetch::LatestRelease{};
  CHECK(mov::cli::token(fetch::Warning{fetch::FetchWarning{
            fetch::FellBack{.from = unit, .to = unit}}}) == "fetch.fell_back");
  CHECK(mov::cli::token(fetch::Warning{mov::io::Warning{
            .code = mov::io::WarningCode::times_reordered, .subject = ""}}) ==
        "warning.times_reordered");
  CHECK(mov::cli::token(fetch::Error{fetch::OutOfMemory{}}) ==
        "fetch.out_of_memory");
  CHECK(mov::cli::token(fetch::Error{fetch::NoData{}}) == "fetch.no_data");
}

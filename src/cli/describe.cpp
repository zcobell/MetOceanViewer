// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/cli/describe.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <variant>

#include "mov/core/datum.hpp"
#include "mov/core/datum_shift.hpp"
#include "mov/core/enum_table.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/time.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/core/units.hpp"
#include "mov/fetch/describe.hpp"
#include "mov/fetch/error.hpp"
#include "mov/io/error.hpp"
#include "mov/io/series_table.hpp"
#include "mov/io/warning.hpp"

namespace mov::cli {

namespace {

// ---- the tables -------------------------------------------------------------
//
// The stable tokens of each enumerator (the phrases are fetch's,
// mov/fetch/describe.hpp). One row per enumerator, in enumerator order;
// in_order and the size check against the last enumerator make a missing,
// extra or misplaced row a compile error.

/// A code and its token.
template <class E>
struct TokenRow {
  constexpr TokenRow(E c, std::string_view t) noexcept : code{c}, token{t} {}
  E code;
  std::string_view token;
};

template <class R, std::size_t N, class E>
constexpr bool in_order(const std::array<R, N>& rows, E last) {
  return static_cast<std::size_t>(last) + 1 == N and
         core::indexed_by_enumerator(rows, &R::code);
}

template <class R, std::size_t N, class E>
constexpr const R& row_of(const std::array<R, N>& rows, E code) {
  return rows[static_cast<std::size_t>(code)];
}

using io::FileOp;
constexpr std::array file_ops{
    TokenRow<FileOp>{FileOp::open, "open"},
    TokenRow<FileOp>{FileOp::create, "create"},
    TokenRow<FileOp>{FileOp::size, "size"},
    TokenRow<FileOp>{FileOp::read, "read"},
    TokenRow<FileOp>{FileOp::write, "write"},
    TokenRow<FileOp>{FileOp::close, "close"},
    TokenRow<FileOp>{FileOp::fsync, "fsync"},
    TokenRow<FileOp>{FileOp::fsync_dir, "fsync_dir"},
    TokenRow<FileOp>{FileOp::rename, "rename"},
    TokenRow<FileOp>{FileOp::permissions, "permissions"},
    TokenRow<FileOp>{FileOp::remove, "remove"},
};
static_assert(in_order(file_ops, FileOp::remove));

using io::ParseErrc;
constexpr std::array parse_codes{
    TokenRow<ParseErrc>{ParseErrc::empty_input, "empty_input"},
    TokenRow<ParseErrc>{ParseErrc::missing_header, "missing_header"},
    TokenRow<ParseErrc>{ParseErrc::wrong_field_count, "wrong_field_count"},
    TokenRow<ParseErrc>{ParseErrc::bad_integer, "bad_integer"},
    TokenRow<ParseErrc>{ParseErrc::bad_number, "bad_number"},
    TokenRow<ParseErrc>{ParseErrc::bad_date, "bad_date"},
    TokenRow<ParseErrc>{ParseErrc::bad_time_units, "bad_time_units"},
    TokenRow<ParseErrc>{ParseErrc::time_out_of_range, "time_out_of_range"},
    TokenRow<ParseErrc>{ParseErrc::out_of_range, "out_of_range"},
    TokenRow<ParseErrc>{ParseErrc::count_mismatch, "count_mismatch"},
    TokenRow<ParseErrc>{ParseErrc::corrupt_record, "corrupt_record"},
    TokenRow<ParseErrc>{ParseErrc::trailing_text, "trailing_text"},
    TokenRow<ParseErrc>{ParseErrc::too_large, "too_large"},
    TokenRow<ParseErrc>{ParseErrc::not_json, "not_json"},
    TokenRow<ParseErrc>{ParseErrc::bad_member, "bad_member"},
    TokenRow<ParseErrc>{ParseErrc::bad_gzip, "bad_gzip"},
    TokenRow<ParseErrc>{ParseErrc::wrong_order, "wrong_order"},
};
static_assert(in_order(parse_codes, ParseErrc::wrong_order));

using io::NcOp;
constexpr std::array nc_ops{
    TokenRow<NcOp>{NcOp::open, "open"},
    TokenRow<NcOp>{NcOp::create, "create"},
    TokenRow<NcOp>{NcOp::close, "close"},
    TokenRow<NcOp>{NcOp::abort, "abort"},
    TokenRow<NcOp>{NcOp::sync, "sync"},
    TokenRow<NcOp>{NcOp::inquire, "inquire"},
    TokenRow<NcOp>{NcOp::get_var, "get_var"},
    TokenRow<NcOp>{NcOp::put_var, "put_var"},
    TokenRow<NcOp>{NcOp::get_att, "get_att"},
    TokenRow<NcOp>{NcOp::put_att, "put_att"},
    TokenRow<NcOp>{NcOp::def_dim, "def_dim"},
    TokenRow<NcOp>{NcOp::def_var, "def_var"},
    TokenRow<NcOp>{NcOp::enddef, "enddef"},
    TokenRow<NcOp>{NcOp::free_string, "free_string"},
};
static_assert(in_order(nc_ops, NcOp::free_string));

using io::FormatErrc;
constexpr std::array format_codes{
    TokenRow<FormatErrc>{FormatErrc::not_this_format, "not_this_format"},
    TokenRow<FormatErrc>{FormatErrc::missing_variable, "missing_variable"},
    TokenRow<FormatErrc>{FormatErrc::missing_dimension, "missing_dimension"},
    TokenRow<FormatErrc>{FormatErrc::missing_attribute, "missing_attribute"},
    TokenRow<FormatErrc>{FormatErrc::partner_variable_missing,
                         "partner_variable_missing"},
    TokenRow<FormatErrc>{FormatErrc::station_count_mismatch,
                         "station_count_mismatch"},
    TokenRow<FormatErrc>{FormatErrc::cold_start_required,
                         "cold_start_required"},
    TokenRow<FormatErrc>{FormatErrc::time_missing, "time_missing"},
    TokenRow<FormatErrc>{FormatErrc::time_out_of_range, "time_out_of_range"},
    TokenRow<FormatErrc>{FormatErrc::time_not_increasing,
                         "time_not_increasing"},
    TokenRow<FormatErrc>{FormatErrc::layer_out_of_range, "layer_out_of_range"},
    TokenRow<FormatErrc>{FormatErrc::wrong_column_count, "wrong_column_count"},
    TokenRow<FormatErrc>{FormatErrc::noncanonical_unit, "noncanonical_unit"},
    TokenRow<FormatErrc>{FormatErrc::duplicate_quantity, "duplicate_quantity"},
    TokenRow<FormatErrc>{FormatErrc::unsupported_version,
                         "unsupported_version"},
    TokenRow<FormatErrc>{FormatErrc::bad_version, "bad_version"},
    TokenRow<FormatErrc>{FormatErrc::no_station_id, "no_station_id"},
    TokenRow<FormatErrc>{FormatErrc::duplicate_station_id,
                         "duplicate_station_id"},
    TokenRow<FormatErrc>{FormatErrc::bad_coordinates, "bad_coordinates"},
    TokenRow<FormatErrc>{FormatErrc::bad_obs_count, "bad_obs_count"},
    TokenRow<FormatErrc>{FormatErrc::padding_not_missing,
                         "padding_not_missing"},
    TokenRow<FormatErrc>{FormatErrc::bad_encoding, "bad_encoding"},
    TokenRow<FormatErrc>{FormatErrc::wet_dry_inconsistent,
                         "wet_dry_inconsistent"},
    TokenRow<FormatErrc>{FormatErrc::bad_flag, "bad_flag"},
    TokenRow<FormatErrc>{FormatErrc::unsupported_layout, "unsupported_layout"},
    TokenRow<FormatErrc>{FormatErrc::unsupported_calendar,
                         "unsupported_calendar"},
    TokenRow<FormatErrc>{FormatErrc::unsupported_crs, "unsupported_crs"},
    TokenRow<FormatErrc>{FormatErrc::projection_unavailable,
                         "projection_unavailable"},
    TokenRow<FormatErrc>{FormatErrc::no_data_variables, "no_data_variables"},
    TokenRow<FormatErrc>{FormatErrc::bad_ancillary, "bad_ancillary"},
    TokenRow<FormatErrc>{FormatErrc::dimension_mismatch, "dimension_mismatch"},
    TokenRow<FormatErrc>{FormatErrc::empty_collection, "empty_collection"},
    TokenRow<FormatErrc>{FormatErrc::invalid_variable_name,
                         "invalid_variable_name"},
    TokenRow<FormatErrc>{FormatErrc::no_samples, "no_samples"},
    TokenRow<FormatErrc>{FormatErrc::too_many_samples, "too_many_samples"},
    TokenRow<FormatErrc>{FormatErrc::bad_option, "bad_option"},
    TokenRow<FormatErrc>{FormatErrc::bad_row_size, "bad_row_size"},
    TokenRow<FormatErrc>{FormatErrc::bad_ragged_index, "bad_ragged_index"},
    TokenRow<FormatErrc>{FormatErrc::inconsistent_metadata,
                         "inconsistent_metadata"},
    TokenRow<FormatErrc>{FormatErrc::ambiguous_station_id,
                         "ambiguous_station_id"},
    TokenRow<FormatErrc>{FormatErrc::refused_link, "refused_link"},
    TokenRow<FormatErrc>{FormatErrc::unexpected_link, "unexpected_link"},
    TokenRow<FormatErrc>{FormatErrc::future_dated, "future_dated"},
    TokenRow<FormatErrc>{FormatErrc::wrong_provider, "wrong_provider"},
    TokenRow<FormatErrc>{FormatErrc::unsupported_cadence,
                         "unsupported_cadence"},
    TokenRow<FormatErrc>{FormatErrc::unsupported_statistic,
                         "unsupported_statistic"},
    TokenRow<FormatErrc>{FormatErrc::time_not_midnight, "time_not_midnight"},
    TokenRow<FormatErrc>{FormatErrc::unknown_provider, "unknown_provider"},
    TokenRow<FormatErrc>{FormatErrc::too_many_stations, "too_many_stations"},
    TokenRow<FormatErrc>{FormatErrc::unsupported_feature,
                         "unsupported_feature"},
    TokenRow<FormatErrc>{FormatErrc::over_limit, "over_limit"},
};
static_assert(in_order(format_codes, FormatErrc::over_limit));

// Tokens only: usage_message composes each code's text around its subject.
constexpr std::array usage_codes{
    TokenRow<UsageErrc>{UsageErrc::missing_command, "missing_command"},
    TokenRow<UsageErrc>{UsageErrc::unknown_command, "unknown_command"},
    TokenRow<UsageErrc>{UsageErrc::unknown_option, "unknown_option"},
    TokenRow<UsageErrc>{UsageErrc::missing_value, "missing_value"},
    TokenRow<UsageErrc>{UsageErrc::unexpected_value, "unexpected_value"},
    TokenRow<UsageErrc>{UsageErrc::repeated_option, "repeated_option"},
    TokenRow<UsageErrc>{UsageErrc::missing_argument, "missing_argument"},
    TokenRow<UsageErrc>{UsageErrc::extra_argument, "extra_argument"},
    TokenRow<UsageErrc>{UsageErrc::bad_value, "bad_value"},
    TokenRow<UsageErrc>{UsageErrc::format_mismatch, "format_mismatch"},
    TokenRow<UsageErrc>{UsageErrc::not_applicable, "not_applicable"},
    TokenRow<UsageErrc>{UsageErrc::legacy_option, "legacy_option"},
    TokenRow<UsageErrc>{UsageErrc::not_in_catalog, "not_in_catalog"},
    TokenRow<UsageErrc>{UsageErrc::not_offered, "not_offered"},
    TokenRow<UsageErrc>{UsageErrc::too_many_samples, "too_many_samples"},
    TokenRow<UsageErrc>{UsageErrc::needs_network, "needs_network"},
};
static_assert(in_order(usage_codes, UsageErrc::needs_network));

// ---- helpers ----------------------------------------------------------------

/// `<file>: ` or nothing.
std::string where(const std::filesystem::path& file) {
  return file.empty() ? std::string{} : printable_path(file) + ": ";
}

std::string in_quotes(std::string_view text) {
  return "'" + printable(text) + "'";
}

Diagnostic error_of(std::string code, std::string message,
                    std::string subject = {}) {
  return Diagnostic{.severity = Severity::error,
                    .code = std::move(code),
                    .message = std::move(message),
                    .subject = std::move(subject),
                    .count = 1};
}

/// The stable token of an io error (`file.open`, `parse.bad_number`).
std::string token_of(const io::Error& error) {
  return std::visit(
      core::Overloaded{
          [](const io::FileError& e) {
            return std::format("file.{}", row_of(file_ops, e.op).token);
          },
          [](const io::ParseError& e) {
            return std::format("parse.{}", row_of(parse_codes, e.code()).token);
          },
          [](const io::NcError& e) {
            return std::format("netcdf.{}", row_of(nc_ops, e.op).token);
          },
          [](const io::FormatError& e) {
            return std::format("format.{}", row_of(format_codes, e.code).token);
          },
          [](const io::Cancelled&) { return std::string{"cancelled"}; }},
      error);
}

/// What an io error is about, for the JSON form.
std::string subject_of(const io::Error& error) {
  return std::visit(
      core::Overloaded{
          [](const io::FileError& e) { return printable_path(e.path); },
          [](const io::ParseError& e) { return printable(e.context()); },
          [](const io::NcError& e) { return printable(e.object); },
          [](const io::FormatError& e) { return printable(e.subject); },
          [](const io::Cancelled&) { return std::string{}; }},
      error);
}

/// The usage errors of the network commands (fetch, stations).
std::string network_usage_message(const UsageError& e,
                                  const std::string& subject) {
  if (e.code == UsageErrc::not_in_catalog) {
    return std::format("station {} is not in {}", subject,
                       printable(e.expected));
  }
  if (e.code == UsageErrc::not_offered) {
    return std::format("station {} does not offer the request: {}", subject,
                       printable(e.expected));
  }
  if (e.code == UsageErrc::too_many_samples) {
    return std::format("{}: {}", printable(e.subject), printable(e.expected));
  }
  return std::format(  // needs_network
      "{} needs the network, and this build of {} has none (it was "
      "built without the Qt layers)",
      subject, program_name);
}

// usage_message in three groups, by the enumerator order that usage_codes
// fixes: the command line's shape, a value, the network commands' checks.

std::string shape_usage_message(const UsageError& e,
                                const std::string& subject) {
  switch (e.code) {
    case UsageErrc::missing_command:
      return "no command given (commands: convert, hwm-stats, fetch, "
             "stations)";
    case UsageErrc::unknown_command:
      return std::format(
          "unknown command {} (commands: convert, hwm-stats, fetch, stations)",
          subject);
    case UsageErrc::unknown_option:
      return std::format("unknown option {}", subject);
    case UsageErrc::extra_argument:
      return std::format("unexpected argument {}", subject);
    case UsageErrc::missing_value:
      return std::format("{}: this option needs a value", subject);
    case UsageErrc::unexpected_value:
      return std::format("{}: this option takes no value", subject);
    case UsageErrc::repeated_option:
      return std::format("{}: this option is given more than once", subject);
    case UsageErrc::missing_argument:
      return std::format("missing {}: {}", printable(e.subject),
                         printable(e.expected));
    default:  // the other groups' (usage_message dispatches)
      break;
  }
  std::unreachable();
}

std::string value_usage_message(const UsageError& e,
                                const std::string& subject) {
  switch (e.code) {
    case UsageErrc::bad_value:
      return std::format("invalid value {} for {}: {}", in_quotes(e.value),
                         printable(e.subject), printable(e.expected));
    case UsageErrc::format_mismatch:
      return std::format("output {}: {}", subject, printable(e.expected));
    case UsageErrc::not_applicable:
      return std::format("{} does not apply: {}", printable(e.subject),
                         printable(e.expected));
    case UsageErrc::legacy_option:
      return std::format("{} is a v4 option: {}", subject,
                         printable(e.expected));
    default:  // the other groups' (usage_message dispatches)
      break;
  }
  std::unreachable();
}

// The groups' bounds; a new enumerator belongs inside its group.
static_assert(std::to_underlying(UsageErrc::extra_argument) + 1 ==
                  std::to_underlying(UsageErrc::bad_value) and
              std::to_underlying(UsageErrc::legacy_option) + 1 ==
                  std::to_underlying(UsageErrc::not_in_catalog));

std::string usage_message(const UsageError& e) {
  const std::string subject = in_quotes(e.subject);
  if (e.code < UsageErrc::bad_value) {
    return shape_usage_message(e, subject);
  }
  if (e.code < UsageErrc::not_in_catalog) {
    return value_usage_message(e, subject);
  }
  return network_usage_message(e, subject);
}

std::string help_command(HelpTopic topic) {
  switch (topic) {
    case HelpTopic::general:
      return std::format("{} --help", program_name);
    case HelpTopic::convert:
      return std::format("{} convert --help", program_name);
    case HelpTopic::hwm_stats:
      return std::format("{} hwm-stats --help", program_name);
    case HelpTopic::fetch:
      return std::format("{} fetch --help", program_name);
    case HelpTopic::stations:
      return std::format("{} stations --help", program_name);
  }
  std::unreachable();  // the switch is total
}

/// fetch::describe's sentence in the CLI's words: a cancel here is always
/// the user's interrupt, and an error an option fixes names the option.
std::string sentence_of(const io::Error& error) {
  if (std::holds_alternative<io::Cancelled>(error)) {
    return "interrupted";
  }
  std::string text = fetch::describe(error);
  const auto* format = std::get_if<io::FormatError>(&error);
  if (format != nullptr and
      format->code == io::FormatErrc::cold_start_required) {
    text += " (give --cold-start)";
  }
  return text;
}

/// The same for a warning: a choice of the reader an option overrules names it.
std::string sentence_of(const io::Warning& warning) {
  constexpr std::array overruled{io::WarningCode::station_axes_exchanged,
                                 io::WarningCode::station_axes_judged_exchanged,
                                 io::WarningCode::station_axes_uncertain};
  std::string text = fetch::describe(warning);
  if (std::ranges::contains(overruled, warning.code)) {
    text += " (--station-axes overrules it)";
  }
  return text;
}

}  // namespace

std::string describe_station_count(std::size_t count) {
  if (count == 0) {
    return "the file has no stations";
  }
  if (count == 1) {
    return "the file has 1 station, index 0";
  }
  return std::format("the file has {} stations, 0 to {}", count, count - 1);
}

Diagnostic describe(const io::Error& error, const std::filesystem::path& file) {
  return error_of(token_of(error),
                  (fetch::names_file(error) ? std::string{} : where(file)) +
                      sentence_of(error),
                  subject_of(error));
}

Diagnostic describe(const io::Warning& warning,
                    const std::filesystem::path& file) {
  return Diagnostic{
      .severity = Severity::warning,
      .code = std::format("warning.{}", io::to_token(warning.code)),
      .message = where(file) + sentence_of(warning),
      .subject = printable(warning.subject),
      .count = warning.count};
}

std::vector<Diagnostic> described(std::span<const io::Warning> warnings,
                                  const std::filesystem::path& file) {
  return core::to_vector(warnings |
                         std::views::transform([&file](const io::Warning& w) {
                           return describe(w, file);
                         }));
}

Diagnostic describe(const UsageError& error) {
  return error_of(
      std::format("usage.{}", row_of(usage_codes, error.code).token),
      std::format("{} (see '{}')", usage_message(error),
                  help_command(error.topic)),
      printable(error.subject));
}

Diagnostic describe(const core::HwmStatsError& error,
                    const std::filesystem::path& file) {
  const std::string at = where(file);
  return std::visit(
      core::Overloaded{
          [&](core::NoWetMarks e) {
            return error_of("hwm.no_wet_marks",
                            std::format("{}all {} marks are dry: no statistics",
                                        at, e.total));
          },
          [&](core::NonFiniteMoments) {
            return error_of(
                "hwm.non_finite_moments",
                std::format("{}the statistics are not finite numbers", at));
          },
          [&](core::TooFewForFreeFit e) {
            return error_of(
                "hwm.too_few_for_free_fit",
                std::format(
                    "{}a fit with an intercept needs at least 2 wet "
                    "marks, and there are {} (leave out --with-intercept)",
                    at, e.wet));
          },
          [&](core::DegenerateObserved) {
            return error_of(
                "hwm.degenerate_observed",
                std::format("{}every observed value is the same (through the "
                            "origin: zero), so no line fits",
                            at));
          }},
      error);
}

Diagnostic describe(const io::UnitRefused& refused, core::UnitSystem system) {
  const std::string_view station = refused.station.view();
  const std::string why = std::visit(
      core::Overloaded{
          [](const core::UnknownUnit&) {
            return std::string{"it has no unit to convert from"};
          },
          [](const core::IncompatibleUnits& e) {
            return std::format(
                "its unit {} is not a unit of that quantity, which is "
                "measured in units such as {}",
                core::symbol(e.from), core::symbol(e.to));
          },
          [](const core::StatisticNotConvertible& e) {
            return std::format(
                "its daily statistic {} does not convert from {} to {} (a "
                "maximum, minimum, mean, mode or median converts; a sum or "
                "standard deviation only without an offset; another "
                "statistic not at all)",
                e.statistic.view(), core::symbol(e.from), core::symbol(e.to));
          }},
      refused.reason);
  return Diagnostic{
      .severity = Severity::error,
      .code = "unit_not_converted",
      .message = printable(std::format(
          "station {}: its {} cannot be written in --units {}: {}", station,
          core::token(refused.quantity), unit_system_word(system), why)),
      .subject = std::string{station}};
}

Diagnostic describe(const io::AssembleError& error) {
  // A station's error: `what` follows "station ID: ".
  const auto at_station = [](std::string code, const core::StationKey& station,
                             std::string_view what) {
    return error_of(
        std::move(code),
        printable(std::format("station {}: {}", station.view(), what)),
        std::string{station.view()});
  };
  const auto datum = [](const std::optional<core::VerticalDatum>& d) {
    return d ? std::string{core::to_string(*d)}
             : std::string{"without a datum"};
  };
  const auto unit = [](const std::optional<core::Unit>& u) {
    return u ? std::format("in {}", core::symbol(*u))
             : std::string{"without a unit"};
  };
  return std::visit(
      core::Overloaded{
          [](const core::TableError&) {
            return error_of("table",
                            "the stations' series do not make one table (an "
                            "internal error)");
          },
          [&](const io::DuplicateQuantity& e) {
            return at_station(
                "duplicate_quantity", e.station,
                std::format("it has two {} series, and a table holds one "
                            "series of a quantity at each station",
                            core::token(e.quantity)));
          },
          [&](const io::QuantityConflict& e) {
            return at_station(
                "quantity_conflict", e.station,
                std::format("its {0} is another quantity than the {0} at "
                            "station {1} (another standard name or label), "
                            "and a table holds one quantity of each name",
                            e.token, e.first_station.view()));
          },
          [&](const io::DatumConflict& e) {
            return at_station(
                "datum_conflict", e.station,
                std::format("its {} is {} here and {} at station {}, and a "
                            "table names one datum for each quantity",
                            core::token(e.quantity), datum(e.found),
                            datum(e.expected), e.first_station.view()));
          },
          [&](const io::UnitConflict& e) {
            return at_station(
                "unit_conflict", e.station,
                std::format("its {} is {} here and {} at station {}, and the "
                            "one does not convert to the other",
                            core::token(e.quantity), unit(e.found),
                            unit(e.expected), e.first_station.view()));
          }},
      error);
}

std::string_view describe(core::SelectionError error) noexcept {
  switch (error) {
    case core::SelectionError::duplicate_index:
      return "an index is given twice";
    case core::SelectionError::out_of_range:
      return "an index is past the last station";
    case core::SelectionError::selection_mismatch:
      return "the selection was made for another file";
  }
  std::unreachable();  // the switch is total
}

Diagnostic thrown_diagnostic(fetch::Thrown thrown) {
  switch (thrown) {
    case fetch::Thrown::out_of_memory:
      return error_of("out_of_memory",
                      "out of memory: the data is too large to hold");
    case fetch::Thrown::other:
      break;
  }
  return error_of("internal", "the work failed unexpectedly (a bug)");
}

std::string_view token(const fetch::Error& error) noexcept {
  return std::visit(
      core::Overloaded{
          [](const fetch::TransportError&) { return "fetch.transport"; },
          [](const fetch::HttpError&) { return "fetch.http"; },
          [](const fetch::RateLimited&) { return "fetch.rate_limited"; },
          [](const fetch::ServiceError&) { return "fetch.service"; },
          [](const fetch::NoData&) { return "fetch.no_data"; },
          [](const fetch::AmbiguousSeries&) {
            return "fetch.ambiguous_series";
          },
          [](const fetch::WrongCollection&) {
            return "fetch.wrong_collection";
          },
          [](const fetch::DeadlineExceeded&) {
            return "fetch.deadline_exceeded";
          },
          [](const fetch::Unalignable&) { return "fetch.unalignable"; },
          [](const fetch::UnsupportedRange&) {
            return "fetch.unsupported_range";
          },
          [](const fetch::PagingError&) { return "fetch.paging"; },
          [](const fetch::DuplicateSeries&) {
            return "fetch.duplicate_series";
          },
          [](const fetch::UnknownSeries&) { return "fetch.unknown_series"; },
          [](const fetch::UnitWithoutExchanges&) {
            return "fetch.unit_without_exchanges";
          },
          [](const fetch::UnitLimit&) { return "fetch.unit_limit"; },
          [](const fetch::ClockOutOfRange&) {
            return "fetch.clock_out_of_range";
          },
          [](const fetch::TaskFailed&) { return "fetch.task_failed"; },
          [](const fetch::OutOfMemory&) { return "fetch.out_of_memory"; },
          [](const fetch::UnitMismatch&) { return "fetch.unit_mismatch"; },
          [](const fetch::MetaMismatch&) { return "fetch.meta_mismatch"; },
          [](const io::FileError&) { return "fetch.file"; },
          [](const io::ParseError&) { return "fetch.parse"; },
          [](const io::NcError&) { return "fetch.netcdf"; },
          [](const io::FormatError&) { return "fetch.format"; },
          [](const core::Cancelled&) { return "fetch.cancelled"; }},
      error);
}

std::string token(const fetch::Warning& warning) {
  return std::visit(
      core::Overloaded{
          [](const io::Warning& w) {
            return std::format("warning.{}", io::to_token(w.code));
          },
          [](const fetch::FetchWarning& w) {
            return std::string{std::visit(
                core::Overloaded{
                    [](const fetch::UnitFailed&) {
                      return "fetch.unit_failed";
                    },
                    [](const fetch::ChainStopped&) {
                      return "fetch.chain_stopped";
                    },
                    [](const fetch::PartlyAbsent&) {
                      return "fetch.partly_absent";
                    },
                    [](const fetch::Retried&) { return "fetch.retried"; },
                    [](const fetch::CooledDown&) {
                      return "fetch.cooled_down";
                    },
                    [](const fetch::FellBack&) { return "fetch.fell_back"; }},
                w)};
          }},
      warning);
}

Diagnostic describe(const NotOnDatum& error, std::string_view station) {
  const std::string why = std::visit(
      core::Overloaded{[](const core::MissingOffset& missing) {
                         return std::format("its height above {} is not known",
                                            core::to_string(missing.datum));
                       },
                       [](const auto& /*no_height*/) {
                         return std::string{
                             "it is not a height above a known datum"};
                       }},
      error.why);
  return Diagnostic{.severity = Severity::error,
                    .code = "fetch.not_on_datum",
                    .message = std::format("station {}: series {}: {}", station,
                                           printable(error.series.view()), why),
                    .subject = std::string{station}};
}

Diagnostic datum_not_applied(const core::gauge::SeriesKey& series,
                             std::string_view station) {
  return Diagnostic{
      .severity = Severity::warning,
      .code = "fetch.datum_not_applied",
      .message = std::format(
          "station {}: series {} is not a height: --datum does not apply to it",
          station, printable(series.view())),
      .subject = std::string{station}};
}

Diagnostic height_unknown_before(core::Time known_from,
                                 std::string_view station) {
  return Diagnostic{
      .severity = Severity::warning,
      .code = "fetch.height_unknown",
      .message = std::format(
          "station {}: no values before {:%F %H:%M} UTC on this datum: how "
          "high "
          "the gauge's zero was then is not known",
          station, std::chrono::floor<std::chrono::minutes>(known_from)),
      .subject = std::string{station}};
}

std::string_view describe(core::coops::NotOffered why) noexcept {
  switch (why) {
    case core::coops::NotOffered::product:
      return "the station has no sensor for this product";
    case core::coops::NotOffered::interval:
      return "the station does not serve this product at this interval";
    case core::coops::NotOffered::predictions:
      return "the station has no tide predictions";
    case core::coops::NotOffered::datum:
      return "the station does not serve this datum";
  }
  std::unreachable();  // the switch is total
}

std::string_view describe(core::usgs::NotOffered why) noexcept {
  switch (why) {
    case core::usgs::NotOffered::parameter:
      return "the site has no series of this parameter";
    case core::usgs::NotOffered::statistic:
      return "the site has this parameter, but not with this statistic";
    case core::usgs::NotOffered::series:
      return "the site has no series with this id";
  }
  std::unreachable();  // the switch is total
}

std::string_view describe(core::ClassBreaksError error) noexcept {
  switch (error) {
    case core::ClassBreaksError::not_finite:
      return "every break must be a finite number";
    case core::ClassBreaksError::too_large:
      return "no break may be beyond 10000 m (32808 ft) either way";
    case core::ClassBreaksError::not_strictly_increasing:
      return "the breaks must increase from left to right";
  }
  std::unreachable();  // the switch is total
}

namespace detail {

std::string_view token(io::FileOp op) noexcept {
  return row_of(file_ops, op).token;
}
std::string_view token(io::ParseErrc code) noexcept {
  return row_of(parse_codes, code).token;
}
std::string_view token(io::NcOp op) noexcept {
  return row_of(nc_ops, op).token;
}
std::string_view token(io::FormatErrc code) noexcept {
  return row_of(format_codes, code).token;
}
std::string_view token(UsageErrc code) noexcept {
  return row_of(usage_codes, code).token;
}

template <>
std::size_t count<io::FileOp>() noexcept {
  return file_ops.size();
}
template <>
std::size_t count<io::ParseErrc>() noexcept {
  return parse_codes.size();
}
template <>
std::size_t count<io::NcOp>() noexcept {
  return nc_ops.size();
}
template <>
std::size_t count<io::FormatErrc>() noexcept {
  return format_codes.size();
}
template <>
std::size_t count<UsageErrc>() noexcept {
  return usage_codes.size();
}

}  // namespace detail

}  // namespace mov::cli

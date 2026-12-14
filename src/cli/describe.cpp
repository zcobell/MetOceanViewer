// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/cli/describe.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <string>
#include <string_view>
#include <system_error>
#include <type_traits>
#include <utility>
#include <variant>

#include "mov/cli/series_output.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/core/units.hpp"
#include "mov/core/utf8.hpp"
#include "mov/io/error.hpp"
#include "mov/io/netcdf_library.hpp"
#include "mov/io/warning.hpp"

namespace mov::cli {

namespace {

// ---- the tables -------------------------------------------------------------
//
// One row per enumerator, in enumerator order; in_order and the size check
// against the last enumerator make a missing, extra or misplaced row a
// compile error. (A switch would say the same, but one case per enumerator
// is a function of fifty branches.)

template <class E>
struct Row {
  constexpr Row(E c, std::string_view t, std::string_view p) noexcept
      : code{c}, token{t}, phrase{p} {}
  E code;
  std::string_view token;
  std::string_view phrase;
};

/// A row with a token only, for codes whose text is composed elsewhere.
template <class E>
struct TokenRow {
  constexpr TokenRow(E c, std::string_view t) noexcept : code{c}, token{t} {}
  E code;
  std::string_view token;
};

template <class R, std::size_t N, class E>
constexpr bool in_order(const std::array<R, N>& rows, E last) {
  if (static_cast<std::size_t>(last) + 1 != N) {
    return false;
  }
  for (std::size_t i = 0; i < N; ++i) {
    if (static_cast<std::size_t>(rows[i].code) != i) {
      return false;
    }
  }
  return true;
}

template <class R, std::size_t N, class E>
constexpr const R& row_of(const std::array<R, N>& rows, E code) {
  return rows[static_cast<std::size_t>(code)];
}

using io::FileOp;
constexpr std::array file_ops{
    Row<FileOp>{FileOp::open, "open", "cannot open"},
    Row<FileOp>{FileOp::create, "create",
                "cannot create the temporary file for"},
    Row<FileOp>{FileOp::size, "size", "cannot read the size of"},
    Row<FileOp>{FileOp::read, "read", "cannot read"},
    Row<FileOp>{FileOp::write, "write", "cannot write"},
    Row<FileOp>{FileOp::close, "close", "cannot close"},
    Row<FileOp>{FileOp::fsync, "fsync", "cannot flush to disk"},
    Row<FileOp>{FileOp::fsync_dir, "fsync_dir",
                "cannot flush the directory entry of"},
    Row<FileOp>{FileOp::rename, "rename", "cannot replace"},
    Row<FileOp>{FileOp::permissions, "permissions",
                "cannot copy the permissions onto"},
    Row<FileOp>{FileOp::remove, "remove", "cannot remove"},
};
static_assert(in_order(file_ops, FileOp::remove));

using io::ParseErrc;
constexpr std::array parse_codes{
    Row<ParseErrc>{ParseErrc::empty_input, "empty_input", "the input is empty"},
    Row<ParseErrc>{ParseErrc::missing_header, "missing_header",
                   "the header is missing"},
    Row<ParseErrc>{ParseErrc::wrong_field_count, "wrong_field_count",
                   "wrong number of fields"},
    Row<ParseErrc>{ParseErrc::bad_integer, "bad_integer", "not an integer"},
    Row<ParseErrc>{ParseErrc::bad_number, "bad_number", "not a number"},
    Row<ParseErrc>{ParseErrc::bad_date, "bad_date", "not a valid date or time"},
    Row<ParseErrc>{ParseErrc::bad_time_units, "bad_time_units",
                   "not a valid time unit"},
    Row<ParseErrc>{ParseErrc::time_out_of_range, "time_out_of_range",
                   "the time is out of range"},
    Row<ParseErrc>{ParseErrc::out_of_range, "out_of_range",
                   "the value is out of range"},
    Row<ParseErrc>{ParseErrc::count_mismatch, "count_mismatch",
                   "the count does not match the lines that follow"},
    Row<ParseErrc>{ParseErrc::corrupt_record, "corrupt_record",
                   "corrupt record"},
    Row<ParseErrc>{ParseErrc::trailing_text, "trailing_text",
                   "unexpected text after the data"},
    Row<ParseErrc>{ParseErrc::too_large, "too_large",
                   "the input is over the read limit"},
    Row<ParseErrc>{ParseErrc::not_json, "not_json", "not JSON"},
    Row<ParseErrc>{ParseErrc::bad_member, "bad_member",
                   "a JSON member is missing, repeated or of the wrong type"},
    Row<ParseErrc>{ParseErrc::bad_gzip, "bad_gzip", "not a valid gzip stream"},
};
static_assert(in_order(parse_codes, ParseErrc::bad_gzip));

using io::NcOp;
constexpr std::array nc_ops{
    Row<NcOp>{NcOp::open, "open", "opening"},
    Row<NcOp>{NcOp::create, "create", "creating"},
    Row<NcOp>{NcOp::close, "close", "closing"},
    Row<NcOp>{NcOp::abort, "abort", "abandoning"},
    Row<NcOp>{NcOp::sync, "sync", "flushing"},
    Row<NcOp>{NcOp::inquire, "inquire", "inquiring about"},
    Row<NcOp>{NcOp::get_var, "get_var", "reading the variable"},
    Row<NcOp>{NcOp::put_var, "put_var", "writing the variable"},
    Row<NcOp>{NcOp::get_att, "get_att", "reading the attribute"},
    Row<NcOp>{NcOp::put_att, "put_att", "writing the attribute"},
    Row<NcOp>{NcOp::def_dim, "def_dim", "defining the dimension"},
    Row<NcOp>{NcOp::def_var, "def_var", "defining the variable"},
    Row<NcOp>{NcOp::enddef, "enddef", "ending the definitions of"},
    Row<NcOp>{NcOp::free_string, "free_string", "freeing the strings of"},
};
static_assert(in_order(nc_ops, NcOp::free_string));

using io::WrapperFault;
constexpr std::array wrapper_faults{
    Row<WrapperFault>{WrapperFault::type_mismatch, "type_mismatch",
                      "the variable has a type this reader cannot take"},
    Row<WrapperFault>{WrapperFault::rank_mismatch, "rank_mismatch",
                      "the variable has the wrong number of dimensions"},
    Row<WrapperFault>{WrapperFault::count_mismatch, "count_mismatch",
                      "the variable has the wrong number of elements"},
    Row<WrapperFault>{WrapperFault::overflow, "overflow", "a size overflows"},
    Row<WrapperFault>{WrapperFault::too_large, "too_large",
                      "the data are over the read limit"},
    Row<WrapperFault>{WrapperFault::zero_length_dim, "zero_length_dim",
                      "a dimension has length 0"},
    Row<WrapperFault>{WrapperFault::name_too_long, "name_too_long",
                      "a name is too long for netCDF"},
    Row<WrapperFault>{WrapperFault::unsupported_unsigned,
                      "unsupported_unsigned",
                      "an unsigned type is not supported here"},
    Row<WrapperFault>{WrapperFault::closed, "closed",
                      "the file was already closed"},
    Row<WrapperFault>{WrapperFault::unrepresentable_path,
                      "unrepresentable_path",
                      "the path cannot be expressed in the system code page"},
};
static_assert(in_order(wrapper_faults, WrapperFault::unrepresentable_path));

using io::FormatErrc;
constexpr std::array format_codes{
    Row<FormatErrc>{FormatErrc::not_this_format, "not_this_format",
                    "not a file of this format"},
    Row<FormatErrc>{FormatErrc::missing_variable, "missing_variable",
                    "a required variable is missing"},
    Row<FormatErrc>{FormatErrc::missing_dimension, "missing_dimension",
                    "a required dimension is missing"},
    Row<FormatErrc>{FormatErrc::missing_attribute, "missing_attribute",
                    "a required attribute is missing"},
    Row<FormatErrc>{FormatErrc::partner_variable_missing,
                    "partner_variable_missing",
                    "one component of a vector is missing"},
    Row<FormatErrc>{FormatErrc::station_count_mismatch,
                    "station_count_mismatch",
                    "the number of stations does not match"},
    Row<FormatErrc>{FormatErrc::cold_start_required, "cold_start_required",
                    "the times have no usable epoch (give --cold-start)"},
    Row<FormatErrc>{FormatErrc::time_missing, "time_missing",
                    "a time is missing"},
    Row<FormatErrc>{FormatErrc::time_out_of_range, "time_out_of_range",
                    "a time is out of range"},
    Row<FormatErrc>{FormatErrc::time_not_increasing, "time_not_increasing",
                    "the times do not increase"},
    Row<FormatErrc>{FormatErrc::layer_out_of_range, "layer_out_of_range",
                    "the layer is out of range"},
    Row<FormatErrc>{FormatErrc::wrong_column_count, "wrong_column_count",
                    "wrong number of value columns (IMEDS holds exactly one "
                    "quantity)"},
    Row<FormatErrc>{FormatErrc::noncanonical_unit, "noncanonical_unit",
                    "a unit that does not convert to its quantity's unit"},
    Row<FormatErrc>{FormatErrc::duplicate_quantity, "duplicate_quantity",
                    "a quantity appears twice"},
    Row<FormatErrc>{FormatErrc::unsupported_version, "unsupported_version",
                    "an unsupported format version"},
    Row<FormatErrc>{FormatErrc::bad_version, "bad_version",
                    "a malformed format version"},
    Row<FormatErrc>{FormatErrc::no_station_id, "no_station_id",
                    "no station id variable"},
    Row<FormatErrc>{FormatErrc::duplicate_station_id, "duplicate_station_id",
                    "a station id appears twice"},
    Row<FormatErrc>{FormatErrc::bad_coordinates, "bad_coordinates",
                    "invalid station coordinates"},
    Row<FormatErrc>{FormatErrc::bad_obs_count, "bad_obs_count",
                    "an invalid sample count"},
    Row<FormatErrc>{FormatErrc::padding_not_missing, "padding_not_missing",
                    "the padding holds values"},
    Row<FormatErrc>{FormatErrc::bad_encoding, "bad_encoding",
                    "text that is not valid UTF-8, or of the wrong type"},
    Row<FormatErrc>{FormatErrc::wet_dry_inconsistent, "wet_dry_inconsistent",
                    "the wet/dry status disagrees with the data"},
    Row<FormatErrc>{FormatErrc::bad_flag, "bad_flag", "an invalid status flag"},
    Row<FormatErrc>{FormatErrc::unsupported_layout, "unsupported_layout",
                    "an unsupported layout"},
    Row<FormatErrc>{FormatErrc::unsupported_calendar, "unsupported_calendar",
                    "an unsupported calendar"},
    Row<FormatErrc>{FormatErrc::unsupported_crs, "unsupported_crs",
                    "an unsupported coordinate reference system"},
    Row<FormatErrc>{FormatErrc::projection_unavailable,
                    "projection_unavailable",
                    "the projection database is not available (set "
                    "MOV_PROJ_DATA to the directory of proj.db)"},
    Row<FormatErrc>{FormatErrc::no_data_variables, "no_data_variables",
                    "no data variables"},
    Row<FormatErrc>{FormatErrc::bad_ancillary, "bad_ancillary",
                    "an invalid ancillary variable"},
    Row<FormatErrc>{FormatErrc::dimension_mismatch, "dimension_mismatch",
                    "a variable has unexpected dimensions"},
    Row<FormatErrc>{FormatErrc::empty_collection, "empty_collection",
                    "there are no stations"},
    Row<FormatErrc>{FormatErrc::invalid_variable_name, "invalid_variable_name",
                    "a quantity name that cannot be a variable name"},
    Row<FormatErrc>{FormatErrc::no_samples, "no_samples",
                    "no station has a sample"},
    Row<FormatErrc>{FormatErrc::too_many_samples, "too_many_samples",
                    "more samples than the format can count"},
    Row<FormatErrc>{FormatErrc::bad_option, "bad_option",
                    "an option the format cannot store"},
    Row<FormatErrc>{FormatErrc::bad_row_size, "bad_row_size",
                    "an invalid ragged row size"},
    Row<FormatErrc>{FormatErrc::bad_ragged_index, "bad_ragged_index",
                    "an invalid ragged station index"},
    Row<FormatErrc>{FormatErrc::inconsistent_metadata, "inconsistent_metadata",
                    "the stations disagree on units or datum"},
    Row<FormatErrc>{FormatErrc::ambiguous_station_id, "ambiguous_station_id",
                    "several variables claim to be the station id"},
    Row<FormatErrc>{FormatErrc::refused_link, "refused_link", "a refused link"},
    Row<FormatErrc>{FormatErrc::unexpected_link, "unexpected_link",
                    "an unexpected link"},
    Row<FormatErrc>{FormatErrc::future_dated, "future_dated",
                    "dated in the future"},
    Row<FormatErrc>{FormatErrc::wrong_provider, "wrong_provider",
                    "a station catalog of another provider"},
    Row<FormatErrc>{FormatErrc::unsupported_cadence, "unsupported_cadence",
                    "daily values where instants are needed, or the reverse"},
    Row<FormatErrc>{FormatErrc::unsupported_statistic, "unsupported_statistic",
                    "a daily statistic the format has no cell method for"},
    Row<FormatErrc>{FormatErrc::time_not_midnight, "time_not_midnight",
                    "a day of a daily file that is not at 00:00"},
};
static_assert(in_order(format_codes, FormatErrc::time_not_midnight));

using io::WarningCode;
// The token is io::to_token's; it is not repeated here.
constexpr std::array warning_codes{
    Row<WarningCode>{WarningCode::times_reordered, "",
                     "rows out of time order were sorted"},
    Row<WarningCode>{WarningCode::duplicate_times_dropped, "",
                     "rows with a repeated time were dropped"},
    Row<WarningCode>{WarningCode::conflicting_duplicate_times, "",
                     "dropped rows held values that differ from the row kept"},
    Row<WarningCode>{WarningCode::legacy_sentinel_masked, "",
                     "legacy missing-value sentinels were read as missing"},
    Row<WarningCode>{WarningCode::nonfinite_masked, "",
                     "NaN or infinite values were read as missing"},
    Row<WarningCode>{WarningCode::unrecognized_unit, "",
                     "an unrecognized unit was kept as text"},
    Row<WarningCode>{WarningCode::partial_record_dropped, "",
                     "a record cut short at the end of the file was dropped"},
    Row<WarningCode>{WarningCode::fewer_snapshots_than_header, "",
                     "fewer records than the header says"},
    Row<WarningCode>{WarningCode::more_snapshots_than_header, "",
                     "more records than the header says"},
    Row<WarningCode>{WarningCode::epoch_used, "",
                     "no cold start given: times count from the epoch of the "
                     "time units"},
    Row<WarningCode>{WarningCode::time_precision_dropped, "",
                     "time digits below the precision kept were dropped"},
    Row<WarningCode>{WarningCode::header_line_skipped, "",
                     "a header line was skipped"},
    Row<WarningCode>{WarningCode::duplicate_station_id_renamed, "",
                     "repeated station ids were made unique"},
    Row<WarningCode>{WarningCode::invalid_utf8_replaced, "",
                     "text that is not UTF-8 was replaced"},
    Row<WarningCode>{WarningCode::foreign_cf, "",
                     "a CF file not written by MetOceanViewer"},
    Row<WarningCode>{WarningCode::crs_assumed, "",
                     "no usable CRS: WGS 84 assumed"},
    Row<WarningCode>{WarningCode::crs_approximate, "",
                     "an approximate coordinate transformation was used"},
    Row<WarningCode>{WarningCode::datum_unknown, "",
                     "an unknown vertical datum was dropped"},
    Row<WarningCode>{WarningCode::tz_assumed_utc, "",
                     "a time zone other than UTC was read as UTC"},
    Row<WarningCode>{WarningCode::skipped_variable, "",
                     "a variable was not read"},
    Row<WarningCode>{WarningCode::minor_newer, "",
                     "a newer minor format version than this reader's"},
    Row<WarningCode>{WarningCode::unknown_provider, "",
                     "an unknown station provider was dropped"},
    Row<WarningCode>{WarningCode::unknown_quantity, "",
                     "an unknown quantity was read as a generic one"},
    Row<WarningCode>{WarningCode::legacy_dialect, "",
                     "a legacy MetOceanViewer v4 station file"},
    Row<WarningCode>{WarningCode::row_shape_changed, "",
                     "a station's rows switch between 6 and 7 fields"},
    Row<WarningCode>{WarningCode::empty_station, "", "a station has no rows"},
    Row<WarningCode>{WarningCode::value_reads_as_missing, "",
                     "values were written that a reader takes as missing"},
    Row<WarningCode>{WarningCode::station_id_not_written, "",
                     "the format has no station id: only names were written"},
    Row<WarningCode>{WarningCode::rows_omitted, "",
                     "missing and dry samples were left out"},
    Row<WarningCode>{WarningCode::crs_mismatch, "",
                     "the CRS given does not match the file's coordinate "
                     "type"},
    Row<WarningCode>{WarningCode::cold_start_differs, "",
                     "the cold start differs from the epoch of the time "
                     "units"},
    Row<WarningCode>{WarningCode::coordinates_from_first_step, "",
                     "station coordinates change over time: the first step "
                     "was used"},
    Row<WarningCode>{WarningCode::unit_converted, "",
                     "a column was converted to its canonical unit"},
    Row<WarningCode>{WarningCode::station_name_substituted, "",
                     "stations without a name were written as \"Station "
                     "<id>\""},
    Row<WarningCode>{WarningCode::native_position_dropped, "",
                     "native (projected) station positions were not kept"},
    Row<WarningCode>{WarningCode::variable_renamed, "",
                     "a variable was given a quantity name"},
    Row<WarningCode>{WarningCode::station_id_substituted, "",
                     "missing station ids were replaced"},
    Row<WarningCode>{WarningCode::quality_flags_ignored, "",
                     "quality flags of an unknown scheme were ignored"},
    Row<WarningCode>{WarningCode::flagged_samples_masked, "",
                     "samples flagged bad were read as missing"},
    Row<WarningCode>{WarningCode::suspect_samples_kept, "",
                     "samples flagged suspect were kept"},
    Row<WarningCode>{WarningCode::provisional_samples, "",
                     "provisional samples were kept"},
    Row<WarningCode>{WarningCode::unknown_sensor, "",
                     "unknown sensors were left out"},
    Row<WarningCode>{WarningCode::station_skipped, "",
                     "stations were left out"},
    Row<WarningCode>{WarningCode::qualified_samples, "",
                     "qualified samples were kept"},
    Row<WarningCode>{WarningCode::series_skipped, "", "series were left out"},
    Row<WarningCode>{WarningCode::validity_ignored, "",
                     "series validity dates were ignored"},
    Row<WarningCode>{WarningCode::newer_content_ignored, "",
                     "content of a newer format version was ignored"},
    Row<WarningCode>{WarningCode::station_lists_disagree, "",
                     "station lists disagree on names or positions"},
};
static_assert(in_order(warning_codes, WarningCode::station_lists_disagree));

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

std::string netcdf_status(const io::NcStatus& status) {
  return std::visit(
      core::Overloaded{[](io::LibraryStatus s) {
                         return std::format(
                             "{} (netCDF-C status {})",
                             printable(io::nc::status_text(s.code)), s.code);
                       },
                       [](WrapperFault f) {
                         return std::string{row_of(wrapper_faults, f).phrase};
                       }},
      status);
}

Diagnostic error_of(std::string code, std::string message,
                    std::string subject = {}) {
  return Diagnostic{.severity = Severity::error,
                    .code = std::move(code),
                    .message = std::move(message),
                    .subject = std::move(subject),
                    .count = 1};
}

Diagnostic describe_file(const io::FileError& e) {
  const std::string path = "'" + printable_path(e.path) + "'";
  const std::string token =
      std::format("file.{}", row_of(file_ops, e.op).token);
  if (e.op == FileOp::size and e.ec == std::errc::file_too_large) {
    return error_of(token, std::format("{} is over the size limit", path),
                    printable_path(e.path));
  }
  return error_of(token,
                  std::format("{} {}: {}", row_of(file_ops, e.op).phrase, path,
                              printable(e.ec.message())),
                  printable_path(e.path));
}

Diagnostic describe_parse(const io::ParseError& e,
                          const std::filesystem::path& file) {
  std::string position = std::format("line {}", e.line());
  if (const auto column = e.column()) {
    position += std::format(", column {}", *column + 1);
  }
  std::string message = std::format("{}{}: {}", where(file), position,
                                    row_of(parse_codes, e.code()).phrase);
  if (not e.context().empty()) {
    message += std::format(": \"{}\"", printable(e.context()));
  }
  return error_of(std::format("parse.{}", row_of(parse_codes, e.code()).token),
                  std::move(message), printable(e.context()));
}

Diagnostic describe_nc(const io::NcError& e,
                       const std::filesystem::path& file) {
  const std::filesystem::path& named = e.file.empty() ? file : e.file;
  std::string object =
      e.object.empty() ? std::string{} : " " + in_quotes(e.object);
  return error_of(
      std::format("netcdf.{}", row_of(nc_ops, e.op).token),
      std::format("{}netCDF error while {}{}: {}", where(named),
                  row_of(nc_ops, e.op).phrase, object, netcdf_status(e.status)),
      printable(e.object));
}

Diagnostic describe_format(const io::FormatError& e,
                           const std::filesystem::path& file) {
  std::string message =
      std::format("{}{}", where(file), row_of(format_codes, e.code).phrase);
  if (not e.subject.empty()) {
    message += std::format(": {}", printable(e.subject));
  }
  if (e.station) {
    message += std::format(" (station {})", *e.station);
  }
  if (e.index) {
    message += std::format(" (index {})", *e.index);
  }
  return error_of(std::format("format.{}", row_of(format_codes, e.code).token),
                  std::move(message), printable(e.subject));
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

/// A code point a terminal acts on rather than shows: C0 and DEL, the C1
/// controls U+0080-U+009F (U+009B is a CSI), and the bidirectional
/// overrides and isolates U+202A-U+202E and U+2066-U+2069, which reorder
/// what follows.
bool acts_on_terminal(std::string_view sequence) {
  const auto byte = [&](std::size_t i) {
    return static_cast<unsigned char>(sequence[i]);
  };
  switch (sequence.size()) {
    case 1:
      return byte(0) < 0x20U or byte(0) == 0x7FU;
    case 2:
      return byte(0) == 0xC2U and byte(1) <= 0x9FU;
    case 3:
      return byte(0) == 0xE2U and
             ((byte(1) == 0x80U and byte(2) >= 0xAAU and byte(2) <= 0xAEU) or
              (byte(1) == 0x81U and byte(2) >= 0xA6U and byte(2) <= 0xA9U));
    default:
      return false;
  }
}

// One printable piece of `text` at its start: a well-formed UTF-8 sequence
// that the terminal shows as it is, or the bytes of anything else, each
// written \xNN (one byte of ill-formed text, all of a sequence the terminal
// would act on).
std::size_t append_printable_piece(std::string& out, std::string_view text) {
  const std::size_t length = core::utf8_sequence_length(text);
  const std::string_view sequence = text.substr(0, length == 0 ? 1 : length);
  if (length == 0 or acts_on_terminal(sequence)) {
    for (const char c : sequence) {
      out += std::format("\\x{:02X}", static_cast<unsigned char>(c));
    }
    return sequence.size();
  }
  out.append(sequence);
  return length;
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

std::string printable(std::string_view text) {
  std::string out;
  out.reserve(text.size());
  while (not text.empty()) {
    text.remove_prefix(append_printable_piece(out, text));
  }
  return out;
}

std::string printable_path(const std::filesystem::path& path) {
  const std::u8string utf8 = path.generic_u8string();
  std::string bytes(utf8.size(), '\0');
  for (std::size_t i = 0; i < utf8.size(); ++i) {
    bytes[i] = static_cast<char>(utf8[i]);
  }
  return printable(std::string_view{bytes});
}

Diagnostic describe(const io::Error& error, const std::filesystem::path& file) {
  return std::visit(
      core::Overloaded{
          [](const io::FileError& e) { return describe_file(e); },
          [&](const io::ParseError& e) { return describe_parse(e, file); },
          [&](const io::NcError& e) { return describe_nc(e, file); },
          [&](const io::FormatError& e) { return describe_format(e, file); },
          [&](io::Cancelled) {
            return error_of("cancelled",
                            std::format("{}interrupted", where(file)));
          }},
      error);
}

Diagnostic describe(const io::Warning& warning,
                    const std::filesystem::path& file) {
  std::string message = std::format("{}{}", where(file),
                                    row_of(warning_codes, warning.code).phrase);
  if (not warning.subject.empty()) {
    message += std::format(": {}", printable(warning.subject));
  }
  if (warning.count != 1) {
    message += std::format(" (count {})", warning.count);
  }
  return Diagnostic{
      .severity = Severity::warning,
      .code = std::format("warning.{}", io::to_token(warning.code)),
      .message = std::move(message),
      .subject = printable(warning.subject),
      .count = warning.count};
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
                std::format("{}a fit with an intercept needs at least 2 wet "
                            "marks, and there are {} (try --through-origin)",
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

Diagnostic describe(const UnitRefused& refused, core::UnitSystem system) {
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

namespace {

// The fetch::Error alternatives in variant order (fetch/error.hpp).
constexpr std::array<std::string_view, 23> fetch_error_tokens{
    "fetch.transport",
    "fetch.http",
    "fetch.rate_limited",
    "fetch.service",
    "fetch.no_data",
    "fetch.ambiguous_series",
    "fetch.wrong_collection",
    "fetch.deadline_exceeded",
    "fetch.unalignable",
    "fetch.unsupported_range",
    "fetch.paging",
    "fetch.duplicate_series",
    "fetch.unit_without_exchanges",
    "fetch.unit_limit",
    "fetch.clock_out_of_range",
    "fetch.task_failed",
    "fetch.unit_mismatch",
    "fetch.meta_mismatch",
    "fetch.file",
    "fetch.parse",
    "fetch.netcdf",
    "fetch.format",
    "fetch.cancelled"};
static_assert(std::variant_size_v<fetch::Error> == fetch_error_tokens.size());
static_assert(std::is_same_v<std::variant_alternative_t<0, fetch::Error>,
                             fetch::TransportError>);
static_assert(
    std::is_same_v<std::variant_alternative_t<4, fetch::Error>, fetch::NoData>);
static_assert(std::is_same_v<std::variant_alternative_t<7, fetch::Error>,
                             fetch::DeadlineExceeded>);
static_assert(std::is_same_v<std::variant_alternative_t<17, fetch::Error>,
                             fetch::MetaMismatch>);
static_assert(std::is_same_v<std::variant_alternative_t<18, fetch::Error>,
                             io::FileError>);
static_assert(std::is_same_v<std::variant_alternative_t<22, fetch::Error>,
                             core::Cancelled>);

}  // namespace

std::string_view token(const fetch::Error& error) noexcept {
  // The static_asserts above make every index a valid one.
  // NOLINTNEXTLINE(cppcoreguidelines-pro-bounds-constant-array-index)
  return fetch_error_tokens[error.index()];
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
    case core::ClassBreaksError::not_strictly_increasing:
      return "the breaks must increase from left to right";
  }
  std::unreachable();  // the switch is total
}

namespace detail {

std::string_view phrase(io::FileOp op) noexcept {
  return row_of(file_ops, op).phrase;
}
std::string_view phrase(io::ParseErrc code) noexcept {
  return row_of(parse_codes, code).phrase;
}
std::string_view phrase(io::NcOp op) noexcept {
  return row_of(nc_ops, op).phrase;
}
std::string_view phrase(io::WrapperFault fault) noexcept {
  return row_of(wrapper_faults, fault).phrase;
}
std::string_view phrase(io::FormatErrc code) noexcept {
  return row_of(format_codes, code).phrase;
}
std::string_view phrase(io::WarningCode code) noexcept {
  return row_of(warning_codes, code).phrase;
}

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
std::size_t count<io::WrapperFault>() noexcept {
  return wrapper_faults.size();
}
template <>
std::size_t count<io::FormatErrc>() noexcept {
  return format_codes.size();
}
template <>
std::size_t count<io::WarningCode>() noexcept {
  return warning_codes.size();
}
template <>
std::size_t count<UsageErrc>() noexcept {
  return usage_codes.size();
}

}  // namespace detail

}  // namespace mov::cli

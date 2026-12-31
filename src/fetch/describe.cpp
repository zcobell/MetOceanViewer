// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/fetch/describe.hpp"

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
#include <variant>

#include "mov/core/enum_table.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/time.hpp"
#include "mov/core/units.hpp"
#include "mov/core/utf8.hpp"
#include "mov/fetch/error.hpp"
#include "mov/fetch/policy.hpp"
#include "mov/io/error.hpp"
#include "mov/io/netcdf_library.hpp"
#include "mov/io/part.hpp"
#include "mov/io/warning.hpp"
#include "mov/io/wire/origin.hpp"
#include "mov/io/wire/service.hpp"

namespace mov::fetch {

namespace {

// ---- the tables -------------------------------------------------------------
//
// One row per enumerator, in enumerator order; in_order and the size check
// against the last enumerator make a missing, extra or misplaced row a
// compile error. (A switch would say the same, but one case per enumerator
// is a function of fifty branches.)

template <class E>
struct Row {
  constexpr Row(E c, std::string_view p) noexcept : code{c}, phrase{p} {}
  E code;
  std::string_view phrase;
};

template <class E, std::size_t N>
constexpr bool in_order(const std::array<Row<E>, N>& rows, E last) {
  return static_cast<std::size_t>(last) + 1 == N and
         core::indexed_by_enumerator(rows, &Row<E>::code);
}

template <class E, std::size_t N>
constexpr std::string_view phrase_of(const std::array<Row<E>, N>& rows,
                                     E code) {
  return rows[static_cast<std::size_t>(code)].phrase;
}

using io::FileOp;
constexpr std::array file_ops{
    Row<FileOp>{FileOp::open, "cannot open"},
    Row<FileOp>{FileOp::create, "cannot create the temporary file for"},
    Row<FileOp>{FileOp::size, "cannot read the size of"},
    Row<FileOp>{FileOp::read, "cannot read"},
    Row<FileOp>{FileOp::write, "cannot write"},
    Row<FileOp>{FileOp::close, "cannot close"},
    Row<FileOp>{FileOp::fsync, "cannot flush to disk"},
    Row<FileOp>{FileOp::fsync_dir, "cannot flush the directory entry of"},
    Row<FileOp>{FileOp::rename, "cannot replace"},
    Row<FileOp>{FileOp::permissions, "cannot copy the permissions onto"},
    Row<FileOp>{FileOp::remove, "cannot remove"},
};
static_assert(in_order(file_ops, FileOp::remove));

using io::ParseErrc;
constexpr std::array parse_codes{
    Row<ParseErrc>{ParseErrc::empty_input, "the input is empty"},
    Row<ParseErrc>{ParseErrc::missing_header, "the header is missing"},
    Row<ParseErrc>{ParseErrc::wrong_field_count, "wrong number of fields"},
    Row<ParseErrc>{ParseErrc::bad_integer, "not an integer"},
    Row<ParseErrc>{ParseErrc::bad_number, "not a number"},
    Row<ParseErrc>{ParseErrc::bad_date, "not a valid date or time"},
    Row<ParseErrc>{ParseErrc::bad_time_units, "not a valid time unit"},
    Row<ParseErrc>{ParseErrc::time_out_of_range, "the time is out of range"},
    Row<ParseErrc>{ParseErrc::out_of_range, "the value is out of range"},
    Row<ParseErrc>{ParseErrc::count_mismatch,
                   "the count does not match the lines that follow"},
    Row<ParseErrc>{ParseErrc::corrupt_record, "corrupt record"},
    Row<ParseErrc>{ParseErrc::trailing_text, "unexpected text after the data"},
    Row<ParseErrc>{ParseErrc::too_large, "the input is over the read limit"},
    Row<ParseErrc>{ParseErrc::not_json, "not JSON"},
    Row<ParseErrc>{ParseErrc::bad_member,
                   "a JSON member is missing, repeated or of the wrong type"},
    Row<ParseErrc>{ParseErrc::bad_gzip, "not a valid gzip stream"},
    Row<ParseErrc>{ParseErrc::wrong_order, "the lines are in the wrong order"},
};
static_assert(in_order(parse_codes, ParseErrc::wrong_order));

using io::NcOp;
constexpr std::array nc_ops{
    Row<NcOp>{NcOp::open, "opening"},
    Row<NcOp>{NcOp::create, "creating"},
    Row<NcOp>{NcOp::close, "closing"},
    Row<NcOp>{NcOp::abort, "abandoning"},
    Row<NcOp>{NcOp::sync, "flushing"},
    Row<NcOp>{NcOp::inquire, "inquiring about"},
    Row<NcOp>{NcOp::get_var, "reading the variable"},
    Row<NcOp>{NcOp::put_var, "writing the variable"},
    Row<NcOp>{NcOp::get_att, "reading the attribute"},
    Row<NcOp>{NcOp::put_att, "writing the attribute"},
    Row<NcOp>{NcOp::def_dim, "defining the dimension"},
    Row<NcOp>{NcOp::def_var, "defining the variable"},
    Row<NcOp>{NcOp::enddef, "ending the definitions of"},
    Row<NcOp>{NcOp::free_string, "freeing the strings of"},
};
static_assert(in_order(nc_ops, NcOp::free_string));

using io::WrapperFault;
constexpr std::array wrapper_faults{
    Row<WrapperFault>{WrapperFault::type_mismatch,
                      "the variable has a type this reader cannot take"},
    Row<WrapperFault>{WrapperFault::rank_mismatch,
                      "the variable has the wrong number of dimensions"},
    Row<WrapperFault>{WrapperFault::count_mismatch,
                      "the variable has the wrong number of elements"},
    Row<WrapperFault>{WrapperFault::overflow, "a size overflows"},
    Row<WrapperFault>{WrapperFault::too_large,
                      "the data are over the read limit"},
    Row<WrapperFault>{WrapperFault::zero_length_dim,
                      "a dimension has length 0"},
    Row<WrapperFault>{WrapperFault::name_too_long,
                      "a name is too long for netCDF"},
    Row<WrapperFault>{WrapperFault::unsupported_unsigned,
                      "an unsigned type is not supported here"},
    Row<WrapperFault>{WrapperFault::closed, "the file was already closed"},
    Row<WrapperFault>{WrapperFault::unrepresentable_path,
                      "the path cannot be expressed in the system code page"},
};
static_assert(in_order(wrapper_faults, WrapperFault::unrepresentable_path));

using io::FormatErrc;
constexpr std::array format_codes{
    Row<FormatErrc>{FormatErrc::not_this_format, "not a file of this format"},
    Row<FormatErrc>{FormatErrc::missing_variable,
                    "a required variable is missing"},
    Row<FormatErrc>{FormatErrc::missing_dimension,
                    "a required dimension is missing"},
    Row<FormatErrc>{FormatErrc::missing_attribute,
                    "a required attribute is missing"},
    Row<FormatErrc>{FormatErrc::partner_variable_missing,
                    "one component of a vector is missing"},
    Row<FormatErrc>{FormatErrc::station_count_mismatch,
                    "the number of stations does not match"},
    Row<FormatErrc>{
        FormatErrc::cold_start_required,
        "the times have no usable epoch: a cold start time is needed"},
    Row<FormatErrc>{FormatErrc::time_missing, "a time is missing"},
    Row<FormatErrc>{FormatErrc::time_out_of_range, "a time is out of range"},
    Row<FormatErrc>{FormatErrc::time_not_increasing,
                    "the times do not increase"},
    Row<FormatErrc>{FormatErrc::layer_out_of_range,
                    "the layer is out of range"},
    Row<FormatErrc>{FormatErrc::wrong_column_count,
                    "wrong number of value columns for this format"},
    Row<FormatErrc>{FormatErrc::noncanonical_unit,
                    "a unit that does not convert to its quantity's unit"},
    Row<FormatErrc>{FormatErrc::duplicate_quantity, "a quantity appears twice"},
    Row<FormatErrc>{FormatErrc::unsupported_version,
                    "an unsupported format version"},
    Row<FormatErrc>{FormatErrc::bad_version, "a malformed format version"},
    Row<FormatErrc>{FormatErrc::no_station_id, "no station id variable"},
    Row<FormatErrc>{FormatErrc::duplicate_station_id,
                    "a station id appears twice"},
    Row<FormatErrc>{FormatErrc::bad_coordinates, "invalid station coordinates"},
    Row<FormatErrc>{FormatErrc::bad_obs_count, "an invalid sample count"},
    Row<FormatErrc>{FormatErrc::padding_not_missing,
                    "the padding holds values"},
    Row<FormatErrc>{FormatErrc::bad_encoding,
                    "text that is not valid UTF-8, or of the wrong type"},
    Row<FormatErrc>{FormatErrc::wet_dry_inconsistent,
                    "the wet/dry status disagrees with the data"},
    Row<FormatErrc>{FormatErrc::bad_flag, "an invalid status flag"},
    Row<FormatErrc>{FormatErrc::unsupported_layout, "an unsupported layout"},
    Row<FormatErrc>{FormatErrc::unsupported_calendar,
                    "an unsupported calendar"},
    Row<FormatErrc>{FormatErrc::unsupported_crs,
                    "an unsupported coordinate reference system"},
    Row<FormatErrc>{FormatErrc::projection_unavailable,
                    "the projection database is not available (set "
                    "MOV_PROJ_DATA to the directory of proj.db)"},
    Row<FormatErrc>{FormatErrc::no_data_variables, "no data variables"},
    Row<FormatErrc>{FormatErrc::bad_ancillary, "an invalid ancillary variable"},
    Row<FormatErrc>{FormatErrc::dimension_mismatch,
                    "a variable has unexpected dimensions"},
    Row<FormatErrc>{FormatErrc::empty_collection, "there are no stations"},
    Row<FormatErrc>{FormatErrc::invalid_variable_name,
                    "a quantity name that cannot be a variable name"},
    Row<FormatErrc>{FormatErrc::no_samples, "no station has a sample"},
    Row<FormatErrc>{FormatErrc::too_many_samples,
                    "more samples than the format can count"},
    Row<FormatErrc>{FormatErrc::bad_option,
                    "an option the format cannot store"},
    Row<FormatErrc>{FormatErrc::bad_row_size, "an invalid ragged row size"},
    Row<FormatErrc>{FormatErrc::bad_ragged_index,
                    "an invalid ragged station index"},
    Row<FormatErrc>{FormatErrc::inconsistent_metadata,
                    "the stations disagree on units or datum"},
    Row<FormatErrc>{FormatErrc::ambiguous_station_id,
                    "several variables claim to be the station id"},
    Row<FormatErrc>{FormatErrc::refused_link, "a refused link"},
    Row<FormatErrc>{FormatErrc::unexpected_link, "an unexpected link"},
    Row<FormatErrc>{FormatErrc::future_dated, "dated in the future"},
    Row<FormatErrc>{FormatErrc::wrong_provider,
                    "a station catalog of another provider"},
    Row<FormatErrc>{FormatErrc::unsupported_cadence,
                    "daily values where instants are needed, or the reverse"},
    Row<FormatErrc>{FormatErrc::unsupported_statistic,
                    "a daily statistic the format has no cell method for"},
    Row<FormatErrc>{FormatErrc::time_not_midnight,
                    "a day of a daily file that is not at 00:00"},
    Row<FormatErrc>{FormatErrc::unknown_provider,
                    "a station catalog of a network this version does not "
                    "know"},
    Row<FormatErrc>{FormatErrc::unsupported_feature,
                    "it needs a newer version of MetOceanViewer"},
    Row<FormatErrc>{FormatErrc::over_limit, "too much for one session"},
};
static_assert(in_order(format_codes, FormatErrc::over_limit));

using io::WarningCode;
// The token is io::to_token's; it is not repeated here.
constexpr std::array warning_codes{
    Row<WarningCode>{WarningCode::times_reordered,
                     "rows out of time order were sorted"},
    Row<WarningCode>{WarningCode::duplicate_times_dropped,
                     "rows with a repeated time were dropped"},
    Row<WarningCode>{WarningCode::conflicting_duplicate_times,
                     "dropped rows held values that differ from the row kept"},
    Row<WarningCode>{WarningCode::legacy_sentinel_masked,
                     "legacy missing-value sentinels were read as missing"},
    Row<WarningCode>{WarningCode::nonfinite_masked,
                     "NaN or infinite values were read as missing"},
    Row<WarningCode>{WarningCode::unrecognized_unit,
                     "an unrecognized unit was kept as text"},
    Row<WarningCode>{WarningCode::partial_record_dropped,
                     "a record cut short at the end of the file was dropped"},
    Row<WarningCode>{WarningCode::fewer_snapshots_than_header,
                     "fewer records than the header says"},
    Row<WarningCode>{WarningCode::more_snapshots_than_header,
                     "more records than the header says"},
    Row<WarningCode>{WarningCode::epoch_used,
                     "no cold start given: times count from the epoch of the "
                     "time units"},
    Row<WarningCode>{WarningCode::time_precision_dropped,
                     "time digits below the precision kept were dropped"},
    Row<WarningCode>{WarningCode::header_line_skipped,
                     "a header line was skipped"},
    Row<WarningCode>{WarningCode::duplicate_station_id_renamed,
                     "repeated station ids were made unique"},
    Row<WarningCode>{WarningCode::invalid_utf8_replaced,
                     "text that is not UTF-8 was replaced"},
    Row<WarningCode>{WarningCode::foreign_cf,
                     "a CF file not written by MetOceanViewer"},
    Row<WarningCode>{WarningCode::crs_assumed, "no usable CRS: WGS 84 assumed"},
    Row<WarningCode>{WarningCode::crs_approximate,
                     "an approximate coordinate transformation was used"},
    Row<WarningCode>{WarningCode::datum_unknown,
                     "an unknown vertical datum was dropped"},
    Row<WarningCode>{WarningCode::tz_assumed_utc,
                     "a time zone other than UTC was read as UTC"},
    Row<WarningCode>{WarningCode::skipped_variable, "a variable was not read"},
    Row<WarningCode>{WarningCode::minor_newer,
                     "a newer minor format version than this reader's"},
    Row<WarningCode>{WarningCode::unknown_provider,
                     "an unknown station provider was dropped"},
    Row<WarningCode>{WarningCode::unknown_quantity,
                     "an unknown quantity was read as a generic one"},
    Row<WarningCode>{WarningCode::legacy_dialect,
                     "a legacy MetOceanViewer v4 station file"},
    Row<WarningCode>{WarningCode::row_shape_changed,
                     "a station's rows switch between 6 and 7 fields"},
    Row<WarningCode>{WarningCode::empty_station, "a station has no rows"},
    Row<WarningCode>{WarningCode::header_units_disagree,
                     "the header names two units: the one beside the datum was "
                     "used"},
    Row<WarningCode>{WarningCode::value_reads_as_missing,
                     "values were written that a reader takes as missing"},
    Row<WarningCode>{WarningCode::station_id_not_written,
                     "the format has no station id: only names were written"},
    Row<WarningCode>{WarningCode::rows_omitted,
                     "missing and dry samples were left out"},
    Row<WarningCode>{WarningCode::crs_mismatch,
                     "the CRS given does not match the file's coordinate "
                     "type"},
    Row<WarningCode>{WarningCode::cold_start_differs,
                     "the cold start differs from the epoch of the time "
                     "units"},
    Row<WarningCode>{WarningCode::coordinates_from_first_step,
                     "station coordinates change over time: the first step "
                     "was used"},
    Row<WarningCode>{WarningCode::unit_converted,
                     "a column was converted to its canonical unit"},
    Row<WarningCode>{WarningCode::station_name_substituted,
                     "stations without a name were written as \"Station "
                     "<id>\""},
    Row<WarningCode>{WarningCode::native_position_dropped,
                     "native (projected) station positions were not kept"},
    Row<WarningCode>{WarningCode::variable_renamed,
                     "a variable was given a quantity name"},
    Row<WarningCode>{WarningCode::station_id_substituted,
                     "missing station ids were replaced"},
    Row<WarningCode>{WarningCode::quality_flags_ignored,
                     "quality flags of an unknown scheme were ignored"},
    Row<WarningCode>{WarningCode::flagged_samples_masked,
                     "samples flagged bad were read as missing"},
    Row<WarningCode>{WarningCode::suspect_samples_kept,
                     "samples flagged suspect were kept"},
    Row<WarningCode>{WarningCode::provisional_samples,
                     "provisional samples were kept"},
    Row<WarningCode>{WarningCode::unknown_sensor,
                     "unknown sensors were left out"},
    Row<WarningCode>{WarningCode::station_skipped, "stations were left out"},
    Row<WarningCode>{WarningCode::qualified_samples,
                     "qualified samples were kept"},
    Row<WarningCode>{WarningCode::series_skipped, "series were left out"},
    Row<WarningCode>{WarningCode::validity_ignored,
                     "series validity dates were ignored"},
    Row<WarningCode>{WarningCode::newer_content_ignored,
                     "content of a newer format version was ignored"},
    Row<WarningCode>{WarningCode::station_lists_disagree,
                     "station lists disagree on names or positions"},
    Row<WarningCode>{WarningCode::station_axes_exchanged,
                     "the file has longitude and latitude exchanged: they "
                     "were put right"},
    Row<WarningCode>{WarningCode::station_axes_judged_exchanged,
                     "longitude and latitude were read as exchanged, judged "
                     "by the center of the run's projection: check the "
                     "positions"},
    Row<WarningCode>{WarningCode::station_axes_uncertain,
                     "longitude and latitude may be exchanged in the file, "
                     "which does not tell: they were read as written, check "
                     "the positions"},
    Row<WarningCode>{WarningCode::wind_unit_ignored,
                     "the wind speeds are labelled in ft, but ADCIRC writes "
                     "them in m s-1: read as m s-1"},
    Row<WarningCode>{WarningCode::extra_station_lines,
                     "lines after the last station of the count were not "
                     "read"},
    Row<WarningCode>{WarningCode::session_layer_dropped,
                     "a layer that needs a newer version was left out"},
    Row<WarningCode>{WarningCode::session_settings_unfit,
                     "a layer whose settings do not fit its data was left "
                     "out"},
    Row<WarningCode>{
        WarningCode::session_station_dropped,
        "a compared station that this version cannot show was left out"},
    Row<WarningCode>{
        WarningCode::session_selection_dropped,
        "the selected station cannot be shown by this version and was left "
        "out"},
    Row<WarningCode>{
        WarningCode::session_answer_dropped,
        "a station's saved data that need a newer version were left out"},
    Row<WarningCode>{WarningCode::session_pair_dropped,
                     "a station's pair that this version cannot make was left "
                     "out"},
    Row<WarningCode>{WarningCode::session_compare_dropped,
                     "the comparison needs a newer version and was left out"},
    Row<WarningCode>{WarningCode::session_measure_replaced,
                     "this version cannot show what Compare showed: it shows "
                     "the observations"},
    Row<WarningCode>{WarningCode::session_datum_dropped,
                     "a datum was dropped of a quantity that has none"},
    Row<WarningCode>{WarningCode::session_range_replaced,
                     "a long time range without its data was not taken: the "
                     "usual one is shown"},
};
static_assert(in_order(warning_codes, WarningCode::session_range_replaced));

// ---- the fetch-only enumerations: exhaustive switches
// -------------------------

[[nodiscard]] std::string_view origin_name(io::wire::Origin o) {
  using io::wire::Origin;
  switch (o) {
    case Origin::coops_data:
      return "NOAA CO-OPS data API";
    case Origin::coops_metadata:
      return "NOAA CO-OPS metadata API";
    case Origin::usgs:
      return "USGS Water Data API";
    case Origin::ndbc:
      return "NDBC";
    case Origin::github:
      break;
  }
  return "GitHub";
}

[[nodiscard]] std::string_view transport_text(TransportErrc c) {
  switch (c) {
    case TransportErrc::inactivity_timeout:
      return "no data arrived for too long";
    case TransportErrc::too_slow:
      return "the transfer was too slow";
    case TransportErrc::connection_refused:
      return "the connection was refused";
    case TransportErrc::connection_closed:
      return "the connection closed early";
    case TransportErrc::host_not_found:
      return "the host was not found";
    case TransportErrc::tls:
      return "the secure connection failed";
    case TransportErrc::redirect_refused:
      return "a redirect was refused";
    case TransportErrc::body_too_large:
      return "the response was too large";
    case TransportErrc::other:
      break;
  }
  return "the network failed";
}

[[nodiscard]] std::string_view service_text(io::wire::ServiceErrc c) {
  using io::wire::ServiceErrc;
  switch (c) {
    case ServiceErrc::station_or_system:
      return "the station is not valid, or the service failed";
    case ServiceErrc::datum_unavailable:
      return "the station does not serve this datum";
    case ServiceErrc::range_exceeded:
      return "the time range is longer than the service serves";
    case ServiceErrc::invalid_parameter:
      return "the service refused a parameter";
    case ServiceErrc::gateway:
      return "the service's gateway failed";
    case ServiceErrc::api_key_invalid:
      return "the API key was refused";
    case ServiceErrc::unexpected_content:
      return "the service sent a page instead of data";
    case ServiceErrc::unknown:
      break;
  }
  return "the service refused the request";
}

[[nodiscard]] std::string_view paging_text(PagingRule r) {
  switch (r) {
    case PagingRule::no_progress:
      return "did not advance in time";
    case PagingRule::empty_page_with_link:
      return "was empty but linked to another";
    case PagingRule::link_repeated:
      return "linked to a page already read";
    case PagingRule::page_limit:
      return "went past the page limit";
    case PagingRule::outside_window:
      break;
  }
  return "held rows outside the window asked for";
}

// ---- helpers ----------------------------------------------------------------

[[nodiscard]] std::string time_text(core::Time t) {
  return std::format("{:%Y-%m-%dT%H:%M:%S}Z",
                     std::chrono::floor<std::chrono::seconds>(t));
}

[[nodiscard]] std::string range_text(core::TimeRange r) {
  return std::format("[{}, {})", time_text(r.begin()), time_text(r.end()));
}

[[nodiscard]] std::string day_text(std::chrono::local_days d) {
  return std::format("{:%Y-%m-%d}",
                     std::chrono::sys_days{d.time_since_epoch()});
}

[[nodiscard]] std::string in_quotes(std::string_view text) {
  return "'" + printable(text) + "'";
}

[[nodiscard]] std::string column_text(const io::ColumnKey& key) {
  return printable(io::format(key));
}

[[nodiscard]] std::string unit_text(const std::optional<core::Unit>& u) {
  return u ? printable(core::symbol(*u)) : std::string{"no unit"};
}

/// C0, DEL and C1.
[[nodiscard]] constexpr bool is_control(char32_t c) {
  return c < 0x20U or (c >= 0x7FU and c <= 0x9FU);
}

/// The marks and controls that reorder text (Trojan Source, CVE-2021-42574).
[[nodiscard]] constexpr bool is_bidi_control(char32_t c) {
  return c == 0x061CU or c == 0x200EU or c == 0x200FU or
         (c >= 0x202AU and c <= 0x202EU) or (c >= 0x2066U and c <= 0x2069U);
}

// ---- io errors --------------------------------------------------------------

[[nodiscard]] std::string netcdf_status(const io::NcStatus& status) {
  return std::visit(
      core::Overloaded{
          [](io::LibraryStatus s) {
            return std::format("{} (netCDF-C status {})",
                               printable(io::nc::status_text(s.code)), s.code);
          },
          [](io::WrapperFault f) { return std::string{phrase(f)}; }},
      status);
}

[[nodiscard]] std::string text_of(const io::FileError& e) {
  const std::string path = "'" + printable_path(e.path) + "'";
  if (e.op == io::FileOp::size and e.ec == std::errc::file_too_large) {
    return std::format("{} is over the size limit", path);
  }
  return std::format("{} {}: {}", phrase(e.op), path,
                     printable(e.ec.message()));
}

[[nodiscard]] std::string text_of(const io::ParseError& e) {
  std::string message = std::format("line {}", e.line());
  if (const auto column = e.column()) {
    message += std::format(", column {}", *column + 1);
  }
  message += std::format(": {}", phrase(e.code()));
  if (not e.context().empty()) {
    message += std::format(": \"{}\"", printable(e.context()));
  }
  return message;
}

[[nodiscard]] std::string text_of(const io::NcError& e) {
  const std::string file =
      e.file.empty() ? std::string{} : printable_path(e.file) + ": ";
  const std::string object =
      e.object.empty() ? std::string{} : " " + in_quotes(e.object);
  return std::format("{}netCDF error while {}{}: {}", file, phrase(e.op),
                     object, netcdf_status(e.status));
}

[[nodiscard]] std::string text_of(const io::FormatError& e) {
  std::string message{phrase(e.code)};
  if (not e.subject.empty()) {
    message += std::format(": {}", printable(e.subject));
  }
  if (e.station) {
    message += std::format(" (station {})", *e.station);
  }
  if (e.index) {
    message += std::format(" (index {})", *e.index);
  }
  return message;
}

[[nodiscard]] std::string text_of(const core::Cancelled& /*e*/) {
  return "cancelled";
}

// ---- fetch's own errors -----------------------------------------------------

[[nodiscard]] std::string text_of(const TransportError& e) {
  return std::format("{}: {}", origin_name(e.origin), transport_text(e.code));
}
[[nodiscard]] std::string text_of(const HttpError& e) {
  return std::format("{}: HTTP status {}", origin_name(e.origin), e.status);
}
[[nodiscard]] std::string text_of(const RateLimited& e) {
  if (e.retry_after) {
    return std::format("{}: too many requests (wait {} s)",
                       origin_name(e.origin), e.retry_after->count());
  }
  return std::format("{}: too many requests", origin_name(e.origin));
}
[[nodiscard]] std::string text_of(const ServiceError& e) {
  if (e.text().empty()) {
    return std::format("{}: {}", origin_name(e.origin()),
                       service_text(e.code()));
  }
  return std::format("{}: {} (\"{}\")", origin_name(e.origin()),
                     service_text(e.code()), printable(e.text()));
}
[[nodiscard]] std::string text_of(const NoData& /*e*/) {
  return "no data for the request";
}
[[nodiscard]] std::string text_of(const AmbiguousSeries& e) {
  return std::format(
      "the site has {} series of this parameter; name a sublocation",
      e.candidates.size());
}
[[nodiscard]] std::string text_of(const WrongCollection& e) {
  return e.requested == core::usgs::Collection::daily
             ? "the series is not a daily series"
             : "the series is not a continuous series";
}
[[nodiscard]] std::string text_of(const DeadlineExceeded& /*e*/) {
  return "the fetch ran past its deadline";
}
[[nodiscard]] std::string text_of(const Unalignable& e) {
  return "the range " + range_text(e.range) + " cannot be aligned";
}
[[nodiscard]] std::string text_of(const UnsupportedRange& e) {
  return std::visit(core::Overloaded{[](const core::TimeRange& r) {
                                       return "the range " + range_text(r);
                                     },
                                     [](const core::DayRange& d) {
                                       return std::format("the days [{}, {})",
                                                          day_text(d.first()),
                                                          day_text(d.end()));
                                     }},
                    e.range) +
         " cannot be named in a request";
}
[[nodiscard]] std::string text_of(const TaskFailed& /*e*/) {
  return "reading the response failed unexpectedly";
}
[[nodiscard]] std::string text_of(const OutOfMemory& /*e*/) {
  return "out of memory: the response or the series is too large to hold";
}
[[nodiscard]] std::string text_of(const PagingError& e) {
  return std::format("page {} {}", e.page, paging_text(e.rule));
}
[[nodiscard]] std::string text_of(const DuplicateSeries& e) {
  return std::format("the site lists series {} twice", e.id.view());
}
[[nodiscard]] std::string text_of(const UnitWithoutExchanges& /*e*/) {
  return "a part of the fetch had no request";
}
[[nodiscard]] std::string text_of(const UnitLimit& e) {
  return std::format("the fetch needs more than {} requests", e.max);
}
[[nodiscard]] std::string text_of(const ClockOutOfRange& e) {
  return "the clock is out of range: " + time_text(e.time);
}
[[nodiscard]] std::string text_of(const io::UnitMismatch& e) {
  return std::format("{}: units {} and {} do not convert",
                     column_text(e.column), unit_text(e.first),
                     unit_text(e.other));
}
[[nodiscard]] std::string text_of(const io::MetaMismatch& e) {
  return std::format("{}: the parts disagree on what they hold",
                     column_text(e.column));
}

[[nodiscard]] std::string ndbc_file_text(const NdbcFile& f) {
  return std::visit(
      core::Overloaded{
          [](const HistoricalFile& h) {
            return std::format("NDBC year file {}", static_cast<int>(h.year));
          },
          [](const MonthlyFile& m) {
            return std::format("NDBC month file {:04}-{:02}",
                               static_cast<int>(m.year),
                               static_cast<unsigned>(m.month));
          },
          [](const LatestMonthFile& m) {
            return std::format("NDBC latest month file {:04}-{:02}",
                               static_cast<int>(m.year),
                               static_cast<unsigned>(m.month));
          },
          [](const RealtimeFile&) {
            return std::string{"NDBC realtime file"};
          }},
      f);
}

}  // namespace

std::string printable(std::string_view text) {
  std::string out;
  out.reserve(text.size());
  const auto escape_bytes = [&out](std::string_view bytes) {
    for (const char c : bytes) {
      out += std::format("\\x{:02X}", static_cast<unsigned char>(c));
    }
  };
  while (not text.empty()) {
    const std::optional<core::Utf8Sequence> decoded = core::utf8_decode(text);
    if (not decoded) {
      escape_bytes(text.substr(0, 1));  // not UTF-8: each bad byte as itself
      text.remove_prefix(1);
      continue;
    }
    const auto [cp, length] = *decoded;
    const std::string_view sequence = text.substr(0, length);
    if (cp == U'\\') {
      out += "\\\\";  // so an escape in the text cannot pass for ours
    } else if (cp < 0x80U and is_control(cp)) {
      escape_bytes(sequence);
    } else if (is_control(cp) or is_bidi_control(cp)) {
      out += std::format("\\u{{{:04X}}}", static_cast<std::uint32_t>(cp));
    } else {
      out.append(sequence);
    }
    text.remove_prefix(length);
  }
  return out;
}

std::string printable_path(const std::filesystem::path& path) {
  const std::u8string utf8 = path.generic_u8string();
  const auto bytes =
      std::ranges::to<std::string>(utf8 | std::views::transform([](char8_t c) {
                                     return static_cast<char>(c);
                                   }));
  return printable(std::string_view{bytes});
}

std::string describe(const io::Error& error) {
  return std::visit([](const auto& e) { return text_of(e); }, error);
}

bool names_file(const io::Error& error) noexcept {
  if (std::holds_alternative<io::FileError>(error)) {
    return true;
  }
  const auto* nc = std::get_if<io::NcError>(&error);
  return nc != nullptr and not nc->file.empty();
}

std::string describe(const Error& error) {
  return std::visit([](const auto& e) { return text_of(e); }, error);
}

std::string describe(const Failure& failure) {
  if (failure.unit) {
    return describe(*failure.unit) + ": " + describe(failure.error);
  }
  return describe(failure.error);
}

std::string describe(const UnitLabel& unit) {
  return std::visit(
      core::Overloaded{
          [](const Window& w) { return "window " + range_text(w.range); },
          [](const DayWindow& d) {
            return std::format("days [{}, {})", day_text(d.days.first()),
                               day_text(d.days.end()));
          },
          [](const Page& p) {
            return std::format("page {} of window {}", p.index + 1,
                               range_text(p.window));
          },
          [](const NdbcFile& f) { return ndbc_file_text(f); },
          [](const Resolution& r) {
            return std::format("series list page {}", r.page + 1);
          },
          [](const CatalogPart& c) {
            return std::format("station list part {}", c.index + 1);
          },
          [](const DatumsPart& d) {
            return std::format("datums.json of listed station {}", d.index + 1);
          },
          [](const LatestRelease&) {
            return std::string{"the latest release"};
          }},
      unit);
}

std::string describe(const io::Warning& warning) {
  std::string message{phrase(warning.code)};
  if (not warning.subject.empty()) {
    message += std::format(": {}", printable(warning.subject));
  }
  if (warning.count != 1) {
    message += std::format(" (count {})", warning.count);
  }
  return message;
}

std::string describe(const Warning& warning) {
  return std::visit(
      core::Overloaded{
          [](const io::Warning& w) { return describe(w); },
          [](const FetchWarning& w) {
            return std::visit(
                core::Overloaded{
                    [](const UnitFailed& f) {
                      return describe(f.unit) +
                             " left out: " + describe(f.error);
                    },
                    [](const ChainStopped& c) {
                      return describe(c.unit) +
                             ": later pages missing: " + describe(c.error);
                    },
                    [](const PartlyAbsent& p) {
                      return describe(p.unit) +
                             std::format(": request {} had no data",
                                         p.slot + 1);
                    },
                    [](const Retried& r) {
                      return describe(r.unit) +
                             std::format(": took {} attempts", r.attempts);
                    },
                    [](const CooledDown& c) {
                      return std::format("{} asked to slow down ({} ms)",
                                         origin_name(c.origin), c.for_.count());
                    },
                    [](const FellBack& f) {
                      return describe(f.from) + " absent, tried " +
                             describe(f.to);
                    }},
                w);
          }},
      warning);
}

std::string_view phrase(io::FileOp op) noexcept {
  return phrase_of(file_ops, op);
}
std::string_view phrase(io::ParseErrc code) noexcept {
  return phrase_of(parse_codes, code);
}
std::string_view phrase(io::NcOp op) noexcept { return phrase_of(nc_ops, op); }
std::string_view phrase(io::WrapperFault fault) noexcept {
  return phrase_of(wrapper_faults, fault);
}
std::string_view phrase(io::FormatErrc code) noexcept {
  return phrase_of(format_codes, code);
}
std::string_view phrase(io::WarningCode code) noexcept {
  return phrase_of(warning_codes, code);
}

template <>
std::size_t enumerator_count<io::FileOp>() noexcept {
  return file_ops.size();
}
template <>
std::size_t enumerator_count<io::ParseErrc>() noexcept {
  return parse_codes.size();
}
template <>
std::size_t enumerator_count<io::NcOp>() noexcept {
  return nc_ops.size();
}
template <>
std::size_t enumerator_count<io::WrapperFault>() noexcept {
  return wrapper_faults.size();
}
template <>
std::size_t enumerator_count<io::FormatErrc>() noexcept {
  return format_codes.size();
}
template <>
std::size_t enumerator_count<io::WarningCode>() noexcept {
  return warning_codes.size();
}

}  // namespace mov::fetch

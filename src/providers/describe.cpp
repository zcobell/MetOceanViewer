// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/providers/describe.hpp"

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <variant>

#include "mov/core/overloaded.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/time.hpp"
#include "mov/core/units.hpp"
#include "mov/fetch/error.hpp"
#include "mov/fetch/policy.hpp"
#include "mov/io/error.hpp"
#include "mov/io/part.hpp"
#include "mov/io/warning.hpp"
#include "mov/io/wire/origin.hpp"
#include "mov/io/wire/service.hpp"

namespace mov::providers {

namespace {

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

[[nodiscard]] std::string_view transport_text(fetch::TransportErrc c) {
  using fetch::TransportErrc;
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

[[nodiscard]] std::string_view paging_text(fetch::PagingRule r) {
  using fetch::PagingRule;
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

// An exhaustive switch: -Wswitch flags a new enumerator without a text.
// #lizard forgives
[[nodiscard]] std::string_view parse_text(io::ParseErrc c) {
  using io::ParseErrc;
  switch (c) {
    case ParseErrc::empty_input:
      return "empty input";
    case ParseErrc::missing_header:
      return "missing header";
    case ParseErrc::wrong_field_count:
      return "wrong number of fields";
    case ParseErrc::bad_integer:
      return "bad integer";
    case ParseErrc::bad_number:
      return "bad number";
    case ParseErrc::bad_date:
      return "bad date";
    case ParseErrc::bad_time_units:
      return "bad time units";
    case ParseErrc::time_out_of_range:
      return "time out of range";
    case ParseErrc::out_of_range:
      return "value out of range";
    case ParseErrc::count_mismatch:
      return "count mismatch";
    case ParseErrc::corrupt_record:
      return "corrupt record";
    case ParseErrc::trailing_text:
      return "trailing text";
    case ParseErrc::too_large:
      return "too large";
    case ParseErrc::not_json:
      return "not JSON";
    case ParseErrc::bad_member:
      return "unexpected JSON member";
    case ParseErrc::bad_gzip:
      break;
  }
  return "bad gzip data";
}

[[nodiscard]] std::string_view file_op_text(io::FileOp op) {
  using io::FileOp;
  switch (op) {
    case FileOp::open:
      return "open";
    case FileOp::create:
      return "create";
    case FileOp::size:
      return "size";
    case FileOp::read:
      return "read";
    case FileOp::write:
      return "write";
    case FileOp::close:
      return "close";
    case FileOp::fsync:
      return "flush";
    case FileOp::fsync_dir:
      return "flush the directory of";
    case FileOp::rename:
      return "rename";
    case FileOp::permissions:
      return "set permissions of";
    case FileOp::remove:
      break;
  }
  return "remove";
}

[[nodiscard]] std::string_view nc_op_text(io::NcOp op) {
  using io::NcOp;
  switch (op) {
    case NcOp::open:
      return "open";
    case NcOp::create:
      return "create";
    case NcOp::close:
      return "close";
    case NcOp::abort:
      return "abort";
    case NcOp::sync:
      return "sync";
    case NcOp::inquire:
      return "inquire";
    case NcOp::get_var:
      return "read variable";
    case NcOp::put_var:
      return "write variable";
    case NcOp::get_att:
      return "read attribute";
    case NcOp::put_att:
      return "write attribute";
    case NcOp::def_dim:
      return "define dimension";
    case NcOp::def_var:
      return "define variable";
    case NcOp::enddef:
      return "end definitions";
    case NcOp::free_string:
      break;
  }
  return "free strings";
}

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

[[nodiscard]] std::string column_text(const io::ColumnKey& key) {
  return escape_server_text(io::format(key));
}

[[nodiscard]] std::string unit_text(const std::optional<core::Unit>& u) {
  return u ? escape_server_text(core::symbol(*u)) : std::string{"no unit"};
}

// An exhaustive switch: -Wswitch flags a new enumerator without a text.
// #lizard forgives
[[nodiscard]] std::string_view format_errc_text(io::FormatErrc c) {
  using io::FormatErrc;
  switch (c) {
    case FormatErrc::not_this_format:
      return "not this format";
    case FormatErrc::missing_variable:
      return "missing variable";
    case FormatErrc::missing_dimension:
      return "missing dimension";
    case FormatErrc::missing_attribute:
      return "missing attribute";
    case FormatErrc::partner_variable_missing:
      return "partner variable missing";
    case FormatErrc::station_count_mismatch:
      return "station count mismatch";
    case FormatErrc::cold_start_required:
      return "cold start required";
    case FormatErrc::time_missing:
      return "time missing";
    case FormatErrc::time_out_of_range:
      return "time out of range";
    case FormatErrc::time_not_increasing:
      return "time not increasing";
    case FormatErrc::layer_out_of_range:
      return "layer out of range";
    case FormatErrc::wrong_column_count:
      return "wrong column count";
    case FormatErrc::noncanonical_unit:
      return "unit not of its quantity";
    case FormatErrc::duplicate_quantity:
      return "quantity named twice";
    case FormatErrc::unsupported_version:
      return "unsupported version";
    case FormatErrc::bad_version:
      return "bad version";
    case FormatErrc::no_station_id:
      return "no station id";
    case FormatErrc::duplicate_station_id:
      return "station listed twice";
    case FormatErrc::bad_coordinates:
      return "bad coordinates";
    case FormatErrc::bad_obs_count:
      return "bad observation count";
    case FormatErrc::padding_not_missing:
      return "padding not missing";
    case FormatErrc::bad_encoding:
      return "bad text encoding";
    case FormatErrc::wet_dry_inconsistent:
      return "wet/dry inconsistent";
    case FormatErrc::bad_flag:
      return "bad flag";
    case FormatErrc::unsupported_layout:
      return "unsupported layout";
    case FormatErrc::unsupported_calendar:
      return "unsupported calendar";
    case FormatErrc::unsupported_crs:
      return "unsupported coordinate system";
    case FormatErrc::projection_unavailable:
      return "projection unavailable";
    case FormatErrc::no_data_variables:
      return "no data variables";
    case FormatErrc::bad_ancillary:
      return "bad ancillary variable";
    case FormatErrc::dimension_mismatch:
      return "dimension mismatch";
    case FormatErrc::empty_collection:
      return "nothing to write";
    case FormatErrc::invalid_variable_name:
      return "invalid variable name";
    case FormatErrc::no_samples:
      return "no samples";
    case FormatErrc::too_many_samples:
      return "too many samples";
    case FormatErrc::bad_option:
      return "bad option";
    case FormatErrc::bad_row_size:
      return "bad row size";
    case FormatErrc::bad_ragged_index:
      return "bad ragged index";
    case FormatErrc::inconsistent_metadata:
      return "inconsistent metadata";
    case FormatErrc::ambiguous_station_id:
      return "ambiguous station id";
    case FormatErrc::refused_link:
      return "refused link";
    case FormatErrc::unexpected_link:
      return "unexpected link";
    case FormatErrc::future_dated:
      return "dated in the future";
    case FormatErrc::wrong_provider:
      return "another provider's catalog";
    case FormatErrc::unsupported_cadence:
      return "daily values where instants are read, or the reverse";
    case FormatErrc::unsupported_statistic:
      return "a daily statistic the format cannot name";
    case FormatErrc::time_not_midnight:
      break;
  }
  return "a day that does not start at midnight";
}

// ---- one text per error alternative -----------------------------------------

[[nodiscard]] std::string text_of(const fetch::TransportError& e) {
  return std::format("{}: {}", origin_name(e.origin), transport_text(e.code));
}
[[nodiscard]] std::string text_of(const fetch::HttpError& e) {
  return std::format("{}: HTTP status {}", origin_name(e.origin), e.status);
}
[[nodiscard]] std::string text_of(const fetch::RateLimited& e) {
  if (e.retry_after) {
    return std::format("{}: too many requests (wait {} s)",
                       origin_name(e.origin), e.retry_after->count());
  }
  return std::format("{}: too many requests", origin_name(e.origin));
}
[[nodiscard]] std::string text_of(const io::wire::ServiceError& e) {
  if (e.text().empty()) {
    return std::format("{}: {}", origin_name(e.origin()),
                       service_text(e.code()));
  }
  return std::format("{}: {} (\"{}\")", origin_name(e.origin()),
                     service_text(e.code()), escape_server_text(e.text()));
}
[[nodiscard]] std::string text_of(const io::wire::NoData& /*e*/) {
  return "no data for the request";
}
[[nodiscard]] std::string text_of(const fetch::AmbiguousSeries& e) {
  return std::format(
      "the site has {} series of this parameter; name a sublocation",
      e.candidates.size());
}
[[nodiscard]] std::string text_of(const fetch::WrongCollection& e) {
  return e.requested == core::usgs::Collection::daily
             ? "the series is not a daily series"
             : "the series is not a continuous series";
}
[[nodiscard]] std::string text_of(const fetch::DeadlineExceeded& /*e*/) {
  return "the fetch ran past its deadline";
}
[[nodiscard]] std::string text_of(const fetch::Unalignable& e) {
  return "the range " + range_text(e.range) + " cannot be aligned";
}
[[nodiscard]] std::string text_of(const fetch::UnsupportedRange& e) {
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
[[nodiscard]] std::string text_of(const fetch::TaskFailed& /*e*/) {
  return "reading the response failed unexpectedly";
}
[[nodiscard]] std::string text_of(const fetch::PagingError& e) {
  return std::format("page {} {}", e.page, paging_text(e.rule));
}
[[nodiscard]] std::string text_of(const fetch::DuplicateSeries& e) {
  return std::format("the site lists series {} twice", e.id.view());
}
[[nodiscard]] std::string text_of(const fetch::UnitWithoutExchanges& /*e*/) {
  return "a part of the fetch had no request";
}
[[nodiscard]] std::string text_of(const fetch::UnitLimit& e) {
  return std::format("the fetch needs more than {} requests", e.max);
}
[[nodiscard]] std::string text_of(const fetch::ClockOutOfRange& e) {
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
[[nodiscard]] std::string text_of(const io::FileError& e) {
  return std::format("cannot {} {}: {}", file_op_text(e.op),
                     escape_server_text(e.path.string()), e.ec.message());
}
[[nodiscard]] std::string text_of(const io::ParseError& e) {
  const std::string where =
      e.column() ? std::format("line {}, column {}", e.line(), *e.column() + 1)
                 : std::format("line {}", e.line());
  return std::format("{} at {}: \"{}\"", parse_text(e.code()), where,
                     escape_server_text(e.context()));
}
[[nodiscard]] std::string text_of(const io::NcError& e) {
  const auto* library = std::get_if<io::LibraryStatus>(&e.status);
  const std::string status =
      library != nullptr ? std::format("netCDF status {}", library->code)
                         : std::string{"netCDF wrapper fault"};
  return std::format("cannot {} {} in {}: {}", nc_op_text(e.op),
                     escape_server_text(e.object),
                     escape_server_text(e.file.string()), status);
}
[[nodiscard]] std::string text_of(const io::FormatError& e) {
  if (e.subject.empty()) {
    return std::string{format_errc_text(e.code)};
  }
  return std::format("{}: {}", format_errc_text(e.code),
                     escape_server_text(e.subject));
}
[[nodiscard]] std::string text_of(const core::Cancelled& /*e*/) {
  return "cancelled";
}

/// One UTF-8 encoded character: its code point and its length in bytes.
struct Utf8Char {
  char32_t code_point;
  std::size_t length;
};

/// The character at the start of `text`, or nullopt when it is not
/// well-formed UTF-8 (a stray continuation, a truncated, overlong or
/// surrogate sequence, or one past U+10FFFF).
[[nodiscard]] std::optional<Utf8Char> decode_utf8(std::string_view text) {
  const auto at = [&](std::size_t k) {
    return static_cast<unsigned char>(text[k]);
  };
  const unsigned char lead = at(0);
  if (lead < 0x80U) {
    return Utf8Char{.code_point = lead, .length = 1};
  }
  std::size_t length = 0;
  char32_t cp = 0;
  char32_t min = 0;
  if ((lead & 0xE0U) == 0xC0U) {
    length = 2;
    cp = lead & 0x1FU;
    min = 0x80U;
  } else if ((lead & 0xF0U) == 0xE0U) {
    length = 3;
    cp = lead & 0x0FU;
    min = 0x800U;
  } else if ((lead & 0xF8U) == 0xF0U) {
    length = 4;
    cp = lead & 0x07U;
    min = 0x10000U;
  } else {
    return std::nullopt;
  }
  if (text.size() < length) {
    return std::nullopt;
  }
  for (std::size_t k = 1; k < length; ++k) {
    if ((at(k) & 0xC0U) != 0x80U) {
      return std::nullopt;
    }
    cp = (cp << 6U) | (at(k) & 0x3FU);
  }
  constexpr char32_t surrogate_first = 0xD800U;
  constexpr char32_t surrogate_last = 0xDFFFU;
  constexpr char32_t last_code_point = 0x10FFFFU;
  if (cp < min or cp > last_code_point or
      (cp >= surrogate_first and cp <= surrogate_last)) {
    return std::nullopt;
  }
  return Utf8Char{.code_point = cp, .length = length};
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

[[nodiscard]] std::string ndbc_file_text(const fetch::NdbcFile& f) {
  return std::visit(
      core::Overloaded{
          [](const fetch::HistoricalFile& h) {
            return std::format("NDBC year file {}", static_cast<int>(h.year));
          },
          [](const fetch::MonthlyFile& m) {
            return std::format("NDBC month file {:04}-{:02}",
                               static_cast<int>(m.year),
                               static_cast<unsigned>(m.month));
          },
          [](const fetch::LatestMonthFile& m) {
            return std::format("NDBC latest month file {:04}-{:02}",
                               static_cast<int>(m.year),
                               static_cast<unsigned>(m.month));
          },
          [](const fetch::RealtimeFile&) {
            return std::string{"NDBC realtime file"};
          }},
      f);
}

}  // namespace

std::string escape_server_text(std::string_view text) {
  std::string out;
  out.reserve(text.size());
  const auto escape_byte = [&out](unsigned char byte) {
    out += std::format("\\x{:02X}", static_cast<unsigned>(byte));
  };
  std::size_t i = 0;
  while (i < text.size()) {
    const auto byte = static_cast<unsigned char>(text[i]);
    if (byte == '\\') {
      out += "\\\\";  // so an escape in the text cannot pass for ours
      ++i;
      continue;
    }
    const std::optional<Utf8Char> c = decode_utf8(text.substr(i));
    if (not c) {
      escape_byte(byte);  // not UTF-8: each bad byte shows as itself
      ++i;
      continue;
    }
    if (c->code_point < 0x80U) {
      if (is_control(c->code_point)) {
        escape_byte(byte);
      } else {
        out += text[i];
      }
    } else if (is_control(c->code_point) or is_bidi_control(c->code_point)) {
      out += std::format("\\u{{{:04X}}}",
                         static_cast<std::uint32_t>(c->code_point));
    } else {
      out.append(text.substr(i, c->length));
    }
    i += c->length;
  }
  return out;
}

std::string describe(const fetch::UnitLabel& unit) {
  return std::visit(
      core::Overloaded{
          [](const fetch::Window& w) {
            return "window " + range_text(w.range);
          },
          [](const fetch::DayWindow& d) {
            return std::format("days [{}, {})", day_text(d.days.first()),
                               day_text(d.days.end()));
          },
          [](const fetch::Page& p) {
            return std::format("page {} of window {}", p.index + 1,
                               range_text(p.window));
          },
          [](const fetch::NdbcFile& f) { return ndbc_file_text(f); },
          [](const fetch::Resolution& r) {
            return std::format("series list page {}", r.page + 1);
          },
          [](const fetch::CatalogPart& c) {
            return std::format("station list part {}", c.index + 1);
          },
          [](const fetch::LatestRelease&) {
            return std::string{"the latest release"};
          }},
      unit);
}

std::string describe(const io::Error& error) {
  return std::visit([](const auto& e) { return text_of(e); }, error);
}

std::string describe(const fetch::Error& error) {
  return std::visit([](const auto& e) { return text_of(e); }, error);
}

std::string describe(const fetch::Failure& failure) {
  if (failure.unit) {
    return describe(*failure.unit) + ": " + describe(failure.error);
  }
  return describe(failure.error);
}

std::string describe(const io::Warning& warning) {
  std::string text{io::to_token(warning.code)};
  if (not warning.subject.empty()) {
    text += " (" + escape_server_text(warning.subject) + ")";
  }
  if (warning.count != 1) {
    text += std::format(" x{}", warning.count);
  }
  return text;
}

std::string describe(const fetch::Warning& warning) {
  return std::visit(
      core::Overloaded{
          [](const io::Warning& w) { return describe(w); },
          [](const fetch::FetchWarning& w) {
            return std::visit(
                core::Overloaded{
                    [](const fetch::UnitFailed& f) {
                      return describe(f.unit) +
                             " left out: " + describe(f.error);
                    },
                    [](const fetch::ChainStopped& c) {
                      return describe(c.unit) +
                             ": later pages missing: " + describe(c.error);
                    },
                    [](const fetch::PartlyAbsent& p) {
                      return describe(p.unit) +
                             std::format(": request {} had no data",
                                         p.slot + 1);
                    },
                    [](const fetch::Retried& r) {
                      return describe(r.unit) +
                             std::format(": took {} attempts", r.attempts);
                    },
                    [](const fetch::CooledDown& c) {
                      return std::format("{} asked to slow down ({} ms)",
                                         origin_name(c.origin), c.for_.count());
                    },
                    [](const fetch::FellBack& f) {
                      return ndbc_file_text(f.from) + " absent, tried " +
                             ndbc_file_text(f.to);
                    }},
                w);
          }},
      warning);
}

std::string describe(const ApiKey& /*key*/) { return "<redacted>"; }

}  // namespace mov::providers

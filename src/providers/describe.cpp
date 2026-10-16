// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/providers/describe.hpp"

#include <array>
#include <chrono>
#include <cstddef>
#include <format>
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

// Indexed by the enumerator's value; the static_assert keeps it in step.
constexpr std::array<std::string_view, 16> parse_texts{
    "empty input",    "missing header",    "wrong number of fields",
    "bad integer",    "bad number",        "bad date",
    "bad time units", "time out of range", "value out of range",
    "count mismatch", "corrupt record",    "trailing text",
    "too large",      "not JSON",          "unexpected JSON member",
    "bad gzip data"};
static_assert(static_cast<std::size_t>(io::ParseErrc::bad_gzip) + 1 ==
                  parse_texts.size(),
              "an io::ParseErrc has no text");

[[nodiscard]] std::string_view parse_text(io::ParseErrc c) {
  return parse_texts[static_cast<std::size_t>(c)];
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

// Indexed by the enumerator's value; the static_assert keeps it in step.
constexpr std::array<std::string_view, 44> format_texts{
    "not this format",
    "missing variable",
    "missing dimension",
    "missing attribute",
    "partner variable missing",
    "station count mismatch",
    "cold start required",
    "time missing",
    "time out of range",
    "time not increasing",
    "layer out of range",
    "wrong column count",
    "unit not of its quantity",
    "quantity named twice",
    "unsupported version",
    "bad version",
    "no station id",
    "station listed twice",
    "bad coordinates",
    "bad observation count",
    "padding not missing",
    "bad text encoding",
    "wet/dry inconsistent",
    "bad flag",
    "unsupported layout",
    "unsupported calendar",
    "unsupported coordinate system",
    "projection unavailable",
    "no data variables",
    "bad ancillary variable",
    "dimension mismatch",
    "nothing to write",
    "invalid variable name",
    "no samples",
    "too many samples",
    "bad option",
    "bad row size",
    "bad ragged index",
    "inconsistent metadata",
    "ambiguous station id",
    "refused link",
    "unexpected link",
    "dated in the future",
    "another provider's catalog"};
static_assert(static_cast<std::size_t>(io::FormatErrc::wrong_provider) + 1 ==
                  format_texts.size(),
              "an io::FormatErrc has no text");

[[nodiscard]] std::string_view format_errc_text(io::FormatErrc c) {
  return format_texts[static_cast<std::size_t>(c)];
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
  return "the range " + range_text(e.range) +
         " is outside the years the service names";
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
  constexpr unsigned char first_printable = 0x20;
  constexpr unsigned char del = 0x7F;
  std::string out;
  out.reserve(text.size());
  for (const char c : text) {
    const auto byte = static_cast<unsigned char>(c);
    if (byte < first_printable or byte == del) {
      out += std::format("\\x{:02X}", static_cast<unsigned>(byte));
    } else {
      out += c;
    }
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

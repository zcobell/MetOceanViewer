// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Writing a station catalog: its canonical text (docs/station-catalog.md
// section 7).

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <expected>
#include <filesystem>
#include <ios>
#include <ostream>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "json_blocks.hpp"
#include "mov/core/datum.hpp"
#include "mov/core/enum_set.hpp"
#include "mov/core/filter_map.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/joined.hpp"
#include "mov/core/provider/capabilities.hpp"
#include "mov/core/provider/coops.hpp"
#include "mov/core/provider/gauge.hpp"
#include "mov/core/provider/network.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/station.hpp"
#include "mov/core/time.hpp"
#include "mov/core/units.hpp"
#include "mov/io/detail/json_write.hpp"
#include "mov/io/detail/reporting.hpp"
#include "mov/io/detail/station_catalog_text.hpp"
#include "mov/io/error.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/io/text_file.hpp"

namespace mov::io {

namespace {

namespace tokens = detail::catalog;
namespace jt = detail::json_text;
using core::provider::Coops;
using core::provider::Ndbc;
using core::provider::Usgs;

using detail::Checked;
using detail::Members;

[[nodiscard]] FormatError refuse(FormatErrc code, std::string_view subject) {
  return detail::format_error(code, std::string{subject});
}

// ---- what the format cannot hold
// -------------------------------------------

Checked check_header(const CatalogHeader& header) {
  if (not jt::four_digit_year(header.generated)) {
    return std::unexpected{refuse(FormatErrc::time_out_of_range, "generated")};
  }
  const bool sources_fit = std::ranges::all_of(
      header.sources,
      [](core::Time retrieved) { return jt::four_digit_year(retrieved); },
      &CatalogSource::retrieved);
  if (not sources_fit) {
    return std::unexpected{refuse(FormatErrc::time_out_of_range, "sources")};
  }
  return {};
}

Checked check_caps(const core::Capabilities<Coops>& /*caps*/,
                   std::string_view /*id*/) {
  return {};
}

// JSON has no literal for a NaN or an infinity.
Checked check_caps(const core::Capabilities<Ndbc>& caps, std::string_view id) {
  if (caps.elevation and
      not std::isfinite(caps.elevation->as(core::LengthUnit::meter))) {
    return std::unexpected{refuse(FormatErrc::bad_coordinates, id)};
  }
  return {};
}

Checked check_caps(const core::Capabilities<Usgs>& caps, std::string_view id) {
  return detail::check_usgs_series(caps.series, id);
}

template <core::PlainGauge P>
detail::GaugeBlock block_of(const core::Capabilities<P>& caps) {
  return {.type = caps.type, .credit = caps.credit, .series = caps.series};
}

template <core::PlainGauge P>
Checked check_caps(const core::Capabilities<P>& caps, std::string_view id) {
  return detail::check_gauge_block(block_of(caps), id);
}

template <CatalogProvider P>
Checked check(const Catalog<P>& catalog) {
  if (auto ok = check_header(catalog.header()); not ok) {
    return ok;
  }
  for (const CatalogEntry<P>& e : catalog.entries()) {
    const std::string_view id = e.station.id.value();
    if (auto ok = detail::check_validity(e.station.validity, id); not ok) {
      return ok;
    }
    if (auto ok = check_caps(e.caps, id); not ok) {
      return ok;
    }
  }
  return {};
}

// ---- text
// -----------------------------------------------------------------------

// `["a","b"]` of the set's members, in enumerator order.
template <class E, class Token>
void append_set(std::string& out, const core::EnumSet<E>& set, Token token_of) {
  out.push_back('[');
  core::append_joined(
      out, core::Enumerators<E>::values | std::views::filter([&set](E e) {
             return set.contains(e);
           }),
      ",",
      [&token_of](std::string& o, E e) { jt::append_string(o, token_of(e)); });
  out.push_back(']');
}

void append_height(std::string& out, core::Length height) {
  jt::append_fixed(out, height.as(core::LengthUnit::meter),
                   tokens::height_decimals);
}

void append_block(std::string& out, const core::Capabilities<Coops>& caps) {
  Members m{out};
  if (not caps.observed.empty()) {
    append_set(m.member("observed"), caps.observed,
               [](core::coops::Observed o) {
                 return tokens::token_of(tokens::observed_tokens, o);
               });
  }
  if (not caps.met.empty()) {
    append_set(m.member("met"), caps.met, [](core::coops::Met x) {
      return tokens::token_of(tokens::met_tokens, x);
    });
  }
  if (caps.air_gap) {
    m.member("air_gap") += "true";
  }
  if (caps.predictions != core::coops::Predictions::none) {
    jt::append_string(
        m.member("predictions"),
        tokens::token_of(tokens::predictions_tokens, caps.predictions));
  }
  if (not caps.datums_offered.empty()) {
    append_set(m.member("datums_offered"), caps.datums_offered,
               tokens::datum_token);
  }
  // An object without members is read as a table that knows MSL.
  if (caps.datums and caps.datums->knows(core::VerticalDatum::msl)) {
    const auto above_msl = core::filter_map(
        core::Enumerators<core::VerticalDatum>::values |
            std::views::filter([](core::VerticalDatum d) {
              return d != core::VerticalDatum::msl;
            }),
        [&table = *caps.datums](core::VerticalDatum d) {
          return table.height_above_msl(d).transform([d](core::Length h) {
            return core::DatumHeight{.datum = d, .height = h};
          });
        });
    Members heights{m.member("datums")};
    std::ranges::for_each(above_msl, [&heights](const core::DatumHeight& row) {
      append_height(heights.member(core::to_string(row.datum)), row.height);
    });
    heights.close();
  }
  m.close();
}

void append_block(std::string& out, const core::Capabilities<Usgs>& caps) {
  Members m{out};
  if (not caps.series.empty()) {
    detail::append_usgs_series(m.member("series"), caps.series);
  }
  m.close();
}

void append_block(std::string& out, const core::Capabilities<Ndbc>& caps) {
  Members m{out};
  const auto text_member = [&m](std::string_view name,
                                const core::StationText& value) {
    if (not value.empty()) {
      jt::append_string(m.member(name), value.view());
    }
  };
  text_member("owner", caps.owner);
  text_member("program", caps.program);
  text_member("platform_type", caps.platform_type);
  if (caps.elevation) {
    append_height(m.member("elevation_m"), tokens::canonical(*caps.elevation));
  }
  m.close();
}

template <core::PlainGauge P>
void append_block(std::string& out, const core::Capabilities<P>& caps) {
  detail::append_gauge_block(out, block_of(caps));
}

template <CatalogProvider P>
void append_station(std::string& out, const CatalogEntry<P>& e) {
  Members m{out};
  jt::append_string(m.member("id"), e.station.id.value());
  jt::append_string(m.member("name"), e.station.name.view());
  const core::Location at = tokens::canonical(e.station.location);
  jt::append_fixed(m.member("lon"), at.lon(), tokens::position_decimals);
  jt::append_fixed(m.member("lat"), at.lat(), tokens::position_decimals);
  detail::append_validity(m, e.station.validity);
  append_block(m.member(tokens::block_name<P>()), e.caps);
  m.close();
}

template <CatalogProvider P>
std::string text_of(const Catalog<P>& catalog) {
  std::string out = "{";
  jt::append_string(out, "format");
  out.push_back(':');
  jt::append_string(out, catalog_format);
  out += ",\"version\":";
  jt::append_string(
      out, std::to_string(catalog_major) + "." + std::to_string(catalog_minor));
  out += ",\"provider\":";
  jt::append_string(out, core::to_token(P::source));
  out += ",\n \"generated\":";
  jt::append_timestamp(out, catalog.header().generated);
  out += ",\n \"sources\":[";
  core::append_joined(out, catalog.header().sources, ",",
                      [](std::string& o, const CatalogSource& source) {
                        Members m{o};
                        jt::append_string(m.member("url"), source.url.view());
                        jt::append_timestamp(m.member("retrieved"),
                                             source.retrieved);
                        m.close();
                      });
  out += "],\n \"stations\":[";
  if (not catalog.empty()) {
    out += '\n';  // each station on its own line
  }
  core::append_joined(
      out, catalog.entries(), ",\n",
      [](std::string& o, const CatalogEntry<P>& e) { append_station(o, e); });
  out += catalog.empty() ? "]}\n" : "\n]}\n";
  return out;
}

}  // namespace

std::expected<std::string, FormatError> format_station_catalog(
    const StationCatalog& catalog) {
  return std::visit(
      [](const auto& c) -> std::expected<std::string, FormatError> {
        return check(c).transform([&c] { return text_of(c); });
      },
      catalog);
}

std::expected<void, Error> write_station_catalog(
    const std::filesystem::path& path, const StationCatalog& catalog) {
  auto bytes = format_station_catalog(catalog);
  if (not bytes) {
    return detail::fail(std::move(bytes).error());
  }
  return write_file_atomic(
      path, [&bytes](std::ostream& out) -> std::expected<void, FileError> {
        out.write(bytes->data(), static_cast<std::streamsize>(bytes->size()));
        return {};
      });
}

}  // namespace mov::io

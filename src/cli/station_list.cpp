// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/cli/station_list.hpp"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <expected>
#include <format>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "mov/cli/coops_products.hpp"
#include "mov/cli/describe.hpp"
#include "mov/cli/network_command.hpp"
#include "mov/core/joined.hpp"
#include "mov/core/provider/capabilities.hpp"
#include "mov/core/provider/coops.hpp"
#include "mov/core/provider/station_type.hpp"
#include "mov/core/station.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/io/error.hpp"
#include "mov/io/station_catalog.hpp"

namespace mov::cli {

namespace {

using core::provider::Coops;
using core::provider::Ndbc;
using core::provider::Usgs;

/// A CSV field (RFC 4180): quoted when it holds a comma, quote, CR or LF.
std::string csv_field(std::string_view text) {
  if (text.find_first_of(",\"\r\n") == std::string_view::npos) {
    return std::string{text};
  }
  std::string out{"\""};
  for (const char c : text) {
    out += c;
    if (c == '"') {
      out += '"';
    }
  }
  out += '"';
  return out;
}

constexpr std::string_view csv_header = "id,name,latitude,longitude,types\n";

template <io::CatalogProvider P>
std::string csv_row(const io::CatalogEntry<P>& e) {
  return std::format(
      "{},{},{:.6f},{:.6f},{}\n", csv_field(e.station.id.value()),
      csv_field(printable(e.station.name.view())), e.station.location.lat(),
      e.station.location.lon(), csv_field(types_text(e)));
}

/// The widest of the texts' sizes, and at least `least`.
template <std::ranges::input_range R>
std::size_t widest(R&& texts, std::size_t least) {
  return std::ranges::fold_left(
      std::forward<R>(texts) |
          std::views::transform([](std::string_view t) { return t.size(); }),
      least, std::ranges::max);
}

template <io::CatalogProvider P>
std::string text_list(std::span<const io::CatalogEntry<P>> entries) {
  const std::vector<std::string> types = core::to_vector(
      entries | std::views::transform([](const io::CatalogEntry<P>& e) {
        const std::string text = types_text(e);
        return text.empty() ? std::string{"-"} : text;
      }));
  const std::size_t id_width =
      widest(entries | std::views::transform([](const io::CatalogEntry<P>& e) {
               return e.station.id.value();
             }),
             2);
  const std::size_t types_width = widest(types, 1);
  std::string out;
  for (const auto& [e, t] : std::views::zip(entries, types)) {
    out += std::format("{:<{}}  {:10.5f}  {:11.5f}  {:<{}}  {}\n",
                       e.station.id.value(), id_width, e.station.location.lat(),
                       e.station.location.lon(), t, types_width,
                       printable(e.station.name.view()));
  }
  return out;
}

template <io::CatalogProvider P>
std::expected<std::string, io::FormatError> json_of(
    const io::CatalogHeader& header,
    std::span<const io::CatalogEntry<P>> entries) {
  // The entries come from one catalog, so their ids are distinct.
  auto catalog = io::Catalog<P>::make(
      header, std::vector<io::CatalogEntry<P>>{entries.begin(), entries.end()});
  if (not catalog) {
    return std::unexpected{
        io::FormatError{.code = io::FormatErrc::duplicate_station_id,
                        .subject = std::string{catalog.error().id.value()}}};
  }
  return io::format_station_catalog(io::StationCatalog{*std::move(catalog)});
}

std::string day_text(std::optional<std::chrono::sys_days> day,
                     std::string_view none) {
  return day ? std::format("{:%F}", *day) : std::string{none};
}

/// The products `fetch coops` takes that the station offers, at their
/// default interval (and in its station datum, which every station serves).
std::string coops_offers(const core::Capabilities<Coops>& caps) {
  const auto offered = [&caps](std::string_view name) {
    auto choice = coops_product(name, std::nullopt, core::coops::Datum::stnd);
    if (not choice) {
      choice = coops_product(name, std::nullopt, std::nullopt);
    }
    return choice and core::offered(caps, choice->product());
  };
  const std::string products =
      core::joined(coops_product_names() | std::views::filter(offered), " ");
  const std::string datums = core::joined(served_datum_names(caps), " ");
  return std::format("products: {}\ndatums:   {}\n",
                     products.empty() ? "(none)" : products, datums);
}

std::string usgs_offers(const core::Capabilities<Usgs>& caps) {
  if (caps.series.empty()) {
    return "series:   (none in the catalog)\n";
  }
  std::string out{"series (parameter statistic id name):\n"};
  for (const auto& s : caps.series.items()) {
    out += std::format(
        "  {} {} {} {}{}\n", s.parameter.view(), s.statistic.view(),
        s.id.view(), printable(s.parameter_name),
        s.sublocation ? std::format(" [{}]", printable(s.sublocation->view()))
                      : std::string{});
  }
  return out;
}

std::string ndbc_offers(const core::Capabilities<Ndbc>& caps) {
  return std::format("owner:    {}\nprogram:  {}\nplatform: {}\n",
                     printable(caps.owner.view()),
                     printable(caps.program.view()),
                     printable(caps.platform_type.view()));
}

std::string offers(const core::Capabilities<Coops>& caps) {
  return coops_offers(caps);
}
std::string offers(const core::Capabilities<Usgs>& caps) {
  return usgs_offers(caps);
}
std::string offers(const core::Capabilities<Ndbc>& caps) {
  return ndbc_offers(caps);
}

template <io::CatalogProvider P>
std::string text_show(const io::CatalogEntry<P>& e) {
  const auto& s = e.station;
  const std::string types = types_text(e);
  return std::format(
      "station:  {}\nname:     {}\nlocation: {:.6f} N, {:.6f} E\n"
      "reports:  {} to {}\ntypes:    {}\n{}",
      s.id.value(), printable(s.name.view()), s.location.lat(),
      s.location.lon(), day_text(s.validity.first(), "unknown"),
      day_text(s.validity.last(), "now"), types.empty() ? "(none)" : types,
      offers(e.caps));
}

}  // namespace

template <io::CatalogProvider P>
std::string types_text(const io::CatalogEntry<P>& entry) {
  const core::TypeSet types = core::station_types(entry.caps);
  return core::joined(core::station_types_of<P>() |
                          std::views::filter([types](core::StationType t) {
                            return types.contains(t);
                          }) |
                          std::views::transform([](core::StationType t) {
                            return core::to_token(t);
                          }),
                      ",");
}

template <io::CatalogProvider P>
std::expected<std::string, io::FormatError> format_station_list(
    const io::CatalogHeader& header,
    std::span<const io::CatalogEntry<P>> entries, ListFormat format) {
  switch (format) {
    case ListFormat::text:
      return text_list(entries);
    case ListFormat::csv: {
      std::string out{csv_header};
      for (const auto& e : entries) {
        out += csv_row(e);
      }
      return out;
    }
    case ListFormat::json:
      break;
  }
  return json_of(header, entries);
}

template <io::CatalogProvider P>
std::expected<std::string, io::FormatError> format_station_show(
    const io::CatalogHeader& header, const io::CatalogEntry<P>& entry,
    ListFormat format) {
  switch (format) {
    case ListFormat::text:
      return text_show(entry);
    case ListFormat::csv:
      return std::string{csv_header} + csv_row(entry);
    case ListFormat::json:
      break;
  }
  return json_of(header, std::span{&entry, 1});
}

template std::string types_text<Coops>(const io::CatalogEntry<Coops>&);
template std::string types_text<Usgs>(const io::CatalogEntry<Usgs>&);
template std::string types_text<Ndbc>(const io::CatalogEntry<Ndbc>&);
template std::expected<std::string, io::FormatError> format_station_list<Coops>(
    const io::CatalogHeader&, std::span<const io::CatalogEntry<Coops>>,
    ListFormat);
template std::expected<std::string, io::FormatError> format_station_list<Usgs>(
    const io::CatalogHeader&, std::span<const io::CatalogEntry<Usgs>>,
    ListFormat);
template std::expected<std::string, io::FormatError> format_station_list<Ndbc>(
    const io::CatalogHeader&, std::span<const io::CatalogEntry<Ndbc>>,
    ListFormat);
template std::expected<std::string, io::FormatError> format_station_show<Coops>(
    const io::CatalogHeader&, const io::CatalogEntry<Coops>&, ListFormat);
template std::expected<std::string, io::FormatError> format_station_show<Usgs>(
    const io::CatalogHeader&, const io::CatalogEntry<Usgs>&, ListFormat);
template std::expected<std::string, io::FormatError> format_station_show<Ndbc>(
    const io::CatalogHeader&, const io::CatalogEntry<Ndbc>&, ListFormat);

}  // namespace mov::cli

// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2027 Zach Cobell

#pragma once

// What station_list.hpp declares, for the files that instantiate it.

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

#include "mov/cli/describe.hpp"
#include "mov/cli/network_command.hpp"
#include "mov/cli/station_list.hpp"
#include "mov/core/joined.hpp"
#include "mov/core/provider/coops.hpp"
#include "mov/core/provider/gauge.hpp"
#include "mov/core/provider/ndbc.hpp"
#include "mov/core/provider/network.hpp"
#include "mov/core/provider/station_type.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/station.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/io/csv_cell.hpp"
#include "mov/io/error.hpp"
#include "mov/io/station_catalog.hpp"

namespace mov::cli {

namespace detail {

inline constexpr std::string_view csv_header =
    "id,name,latitude,longitude,types\n";

template <io::CatalogProvider P>
std::string csv_row(const io::CatalogEntry<P>& e) {
  return std::format(
      "{},{},{:.6f},{:.6f},{}\n", io::csv_text(e.station.id.value()),
      io::csv_text(printable(e.station.name.view())), e.station.location.lat(),
      e.station.location.lon(), io::csv_text(types_text(e)));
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

[[nodiscard]] std::string day_text(std::optional<std::chrono::sys_days> day,
                                   std::string_view none);

/// What `stations show` says that the station offers, line by line.
[[nodiscard]] std::string offers(
    const core::Capabilities<core::provider::Coops>& caps);
[[nodiscard]] std::string offers(
    const core::Capabilities<core::provider::Usgs>& caps);
[[nodiscard]] std::string offers(
    const core::Capabilities<core::provider::Ndbc>& caps);
[[nodiscard]] std::string offers(const core::gauge::OfferedSet& series,
                                 const core::StationText* credit);
template <core::PlainGauge P>
[[nodiscard]] std::string offers(const core::Capabilities<P>& caps) {
  return offers(caps.series, caps.credit ? &*caps.credit : nullptr);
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

}  // namespace detail

template <io::CatalogProvider P>
std::string types_text(core::TypeSet types) {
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
      return detail::text_list(entries);
    case ListFormat::csv: {
      std::string out{detail::csv_header};
      for (const auto& e : entries) {
        out += detail::csv_row(e);
      }
      return out;
    }
    case ListFormat::json:
      break;
  }
  return detail::json_of(header, entries);
}

template <io::CatalogProvider P>
std::expected<std::string, io::FormatError> format_station_show(
    const io::CatalogHeader& header, const io::CatalogEntry<P>& entry,
    ListFormat format) {
  switch (format) {
    case ListFormat::text:
      return detail::text_show(entry);
    case ListFormat::csv:
      return std::string{detail::csv_header} + detail::csv_row(entry);
    case ListFormat::json:
      break;
  }
  return detail::json_of(header, std::span{&entry, 1});
}

}  // namespace mov::cli

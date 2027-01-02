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
#include "mov/core/provider/query_defaults.hpp"
#include "mov/core/provider/station_type.hpp"
#include "mov/core/station.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/io/csv_cell.hpp"
#include "mov/io/error.hpp"
#include "mov/io/station_catalog.hpp"
#include "station_list_templates.hpp"

namespace mov::cli {

using core::provider::Coops;
using core::provider::Ndbc;
using core::provider::Usgs;

namespace detail {

std::string day_text(std::optional<std::chrono::sys_days> day,
                     std::string_view none) {
  return day ? std::format("{:%F}", *day) : std::string{none};
}

/// The products `fetch coops` takes that the station offers, at their
/// default interval (and at the station's default datum, which it serves).
std::string offers(const core::Capabilities<Coops>& caps) {
  const auto offered =
      [&caps, datum = core::coops::default_datum(caps)](std::string_view name) {
        auto choice = coops_product(name, std::nullopt, datum);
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

std::string offers(const core::Capabilities<Usgs>& caps) {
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

std::string offers(const core::Capabilities<Ndbc>& caps) {
  return std::format("owner:    {}\nprogram:  {}\nplatform: {}\n",
                     printable(caps.owner.view()),
                     printable(caps.program.view()),
                     printable(caps.platform_type.view()));
}

namespace {

/// "obs  Water level (water_level, m), predicted by pre" and a line of the
/// datums that its heights can be put on.
std::string offered_line(const core::gauge::OfferedSeries& s) {
  std::string out = std::format("  {}  {} ({}, {})", printable(s.key.view()),
                                printable(s.label.view()),
                                core::token(s.quantity), core::symbol(s.unit));
  if (s.predicted_by) {
    out += std::format(", predicted by {}", printable(s.predicted_by->view()));
  }
  if (s.days.first()) {
    out += std::format(", from {}", day_text(s.days.first(), ""));
  }
  out += '\n';
  if (s.zero) {
    auto reached = core::every_vertical_datum |
                   std::views::filter([&s](core::VerticalDatum datum) {
                     return s.zero->reaches(datum);
                   }) |
                   std::views::transform([](core::VerticalDatum datum) {
                     return core::to_string(datum);
                   });
    out += std::format("    on {}; --datum {}\n",
                       core::to_string(s.zero->native()),
                       core::joined(reached, ", "));
  }
  return out;
}

}  // namespace

std::string offers(const core::gauge::OfferedSet& series,
                   const core::StationText* credit) {
  const std::string lines =
      core::joined(series.view() | std::views::transform(&offered_line), "");
  return std::format("{}series (key, label, quantity and unit):\n{}",
                     credit != nullptr ? std::format("credit:   {}\n",
                                                     printable(credit->view()))
                                       : std::string{},
                     lines);
}

}  // namespace detail

template std::string types_text<Coops>(core::TypeSet);
template std::string types_text<Usgs>(core::TypeSet);
template std::string types_text<Ndbc>(core::TypeSet);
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

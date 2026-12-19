// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/search_fold.hpp"

#include <QChar>
#include <QString>
#include <concepts>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "mov/core/station.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/view/search.hpp"
#include "mov/view/station_ref.hpp"

namespace mov::app {

namespace {

[[nodiscard]] QString from_utf8(std::string_view text) {
  return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

/// The id users know a station by besides its own: a USGS id without its
/// agency ("01646500" for "USGS-01646500"). Empty for the others.
template <io::CatalogProvider P>
[[nodiscard]] std::string id_alias(const core::StationId<P>& id) {
  if constexpr (std::same_as<P, core::provider::Usgs>) {
    const std::string_view text = id.value();
    return fold_for_search(from_utf8(text.substr(text.find('-') + 1)));
  } else {
    return {};
  }
}

}  // namespace

std::string fold_for_search(const QString& text) {
  QString bare;
  const QString decomposed = text.normalized(QString::NormalizationForm_KD);
  bare.reserve(decomposed.size());
  for (const QChar c : decomposed) {
    if (not c.isMark()) {
      bare.append(c);
    }
  }
  return bare.toCaseFolded().toStdString();
}

template <io::CatalogProvider P>
view::SearchEntry search_entry_of(const core::GaugeStation<P>& station) {
  return view::SearchEntry{
      .ref = view::CatalogRef<P>{.id = station.id},
      .id = fold_for_search(from_utf8(station.id.value())),
      .id_alias = id_alias(station.id),
      .name = fold_for_search(from_utf8(station.name.view())),
      .location = station.location};
}

template <io::CatalogProvider P>
view::SearchIndex search_index_of(const io::Catalog<P>& catalog) {
  std::vector<view::SearchEntry> entries;
  entries.reserve(catalog.size());
  for (const auto& entry : catalog.entries()) {
    entries.push_back(search_entry_of(entry.station));
  }
  return view::SearchIndex{std::move(entries)};
}

template view::SearchEntry search_entry_of(
    const core::GaugeStation<core::provider::Coops>&);
template view::SearchEntry search_entry_of(
    const core::GaugeStation<core::provider::Usgs>&);
template view::SearchEntry search_entry_of(
    const core::GaugeStation<core::provider::Ndbc>&);
template view::SearchIndex search_index_of(const io::CoopsCatalog&);
template view::SearchIndex search_index_of(const io::UsgsCatalog&);
template view::SearchIndex search_index_of(const io::NdbcCatalog&);

}  // namespace mov::app

// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/station_search.hpp"

#include <QAbstractListModel>
#include <QByteArray>
#include <QHash>
#include <QModelIndex>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariant>
#include <algorithm>
#include <array>
#include <cstddef>
#include <iterator>
#include <numeric>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "mov/app/provider_layer.hpp"
#include "mov/app/search_fold.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/station.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/view/camera_view.hpp"
#include "mov/view/network_rows.hpp"
#include "mov/view/saved_station.hpp"
#include "mov/view/search.hpp"
#include "mov/view/station_ref.hpp"

namespace mov::app {

namespace {

using Section = StationListModel::Section;

[[nodiscard]] QString to_qstring(std::string_view text) {
  return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

/// A station as its installed layer has it, if it does.
struct LookedUp {
  QString name;
  QString id;
  QString provider;
  QString provider_label;
  std::optional<core::Location> at;
};

[[nodiscard]] LookedUp look_up(const StationLayers& layers,
                               const view::StationRef& ref) {
  return std::visit(
      core::Overloaded{
          [&layers]<io::CatalogProvider P>(const view::CatalogRef<P>& r) {
            const SharedLayer<P>& layer = layers.layer<P>();
            const auto* const entry =
                layer ? layer->catalog->find(r.id) : nullptr;
            const QString id = to_qstring(r.id.value());
            LookedUp found{.name = id,
                           .id = id,
                           .provider = to_qstring(core::to_token(P::source)),
                           .provider_label = to_qstring(
                               view::network_table[view::network_of<P>].label),
                           .at = std::nullopt};
            if (entry != nullptr) {
              const std::string_view name = entry->station.name.view();
              found.name = name.empty() ? id : to_qstring(name);
              found.at = entry->station.location;
            }
            return found;
          },
          // Search, favorites and recents name catalog stations only (a
          // project layer's search arrives with G13).
          [](const view::ProjectStationRef&) {
            return LookedUp{.name = {},
                            .id = {},
                            .provider = {},
                            .provider_label = {},
                            .at = std::nullopt};
          }},
      ref);
}

[[nodiscard]] QString section_title(StationRow::Section section) {
  switch (section) {
    case StationRow::Section::Favorites:
      return QStringLiteral("Favorites");
    case StationRow::Section::Results:
      return QStringLiteral("Stations");
    case StationRow::Section::Recents:
      return QStringLiteral("Recent");
  }
  return {};
}

[[nodiscard]] std::optional<std::string> favorite_key(
    const view::StationRef& ref) {
  return view::saved_station_of(ref).transform(view::format_saved_station);
}

/// Whether `provider_index` (0: all; else network_table's
/// provider_index - 1) lets `ref`'s provider through.
[[nodiscard]] bool shown_by(int provider_index, const view::StationRef& ref) {
  return std::visit(
      core::Overloaded{
          [provider_index]<io::CatalogProvider P>(const view::CatalogRef<P>&) {
            const auto shown = static_cast<std::size_t>(provider_index);
            return shown == 0 or shown - 1 == view::network_of<P>;
          },
          [](const view::ProjectStationRef&) { return false; }},
      ref);
}

/// `ref`'s search entry, if an installed layer has the station.
[[nodiscard]] std::optional<view::SearchEntry> entry_of(
    const StationLayers& layers, const view::StationRef& ref) {
  return std::visit(
      core::Overloaded{
          [&layers]<io::CatalogProvider P>(const view::CatalogRef<P>& r)
              -> std::optional<view::SearchEntry> {
            const SharedLayer<P>& layer = layers.layer<P>();
            const auto* const entry =
                layer ? layer->catalog->find(r.id) : nullptr;
            if (entry == nullptr) {
              return std::nullopt;
            }
            return search_entry_of(entry->station);
          },
          [](const view::ProjectStationRef&)
              -> std::optional<view::SearchEntry> { return std::nullopt; }},
      ref);
}

/// The installed layers' indexes that `provider_index` lets through (0:
/// all; else network_table's provider_index - 1).
[[nodiscard]] std::vector<const view::SearchIndex*> indexes_of(
    const StationLayers& layers, int provider_index) {
  std::vector<const view::SearchIndex*> out;
  const auto add = [&]<io::CatalogProvider P>(const SharedLayer<P>& layer) {
    const auto shown = static_cast<std::size_t>(provider_index);
    if (layer and (shown == 0 or shown - 1 == view::network_of<P>)) {
      out.push_back(&layer->search);
    }
  };
  add(layers.layer<core::provider::Coops>());
  add(layers.layer<core::provider::Usgs>());
  add(layers.layer<core::provider::Ndbc>());
  return out;
}

}  // namespace

// ---- StationListModel ----

StationListModel::StationListModel(QObject* parent)
    : QAbstractListModel{parent} {}

StationListModel::~StationListModel() = default;

void StationListModel::set_section(Section section,
                                   std::vector<StationRow> rows) {
  const auto at = static_cast<std::size_t>(section);
  const auto earlier = std::span{counts_}.first(at);
  const std::size_t first = std::reduce(earlier.begin(), earlier.end());
  const std::size_t count = rows.size();
  replace(first, counts_[at], std::move(rows));
  counts_[at] = count;
}

void StationListModel::replace(std::size_t first, std::size_t count,
                               std::vector<StationRow> rows) {
  const auto at = [this](std::size_t i) {
    return std::next(rows_.begin(), static_cast<std::ptrdiff_t>(i));
  };
  const auto row = [](std::size_t i) { return static_cast<int>(i); };
  // In place over the common length: the delegates stay.
  const std::size_t common = std::min(count, rows.size());
  std::optional<std::size_t> first_changed;
  std::size_t last_changed = 0;
  for (std::size_t i = 0; i < common; ++i) {
    StationRow& old = rows_[first + i];
    if (old != rows[i]) {
      old = std::move(rows[i]);
      first_changed = first_changed.value_or(first + i);
      last_changed = first + i;
    }
  }
  if (first_changed) {
    Q_EMIT dataChanged(index(row(*first_changed)), index(row(last_changed)));
  }
  if (count > common) {
    beginRemoveRows({}, row(first + common), row(first + count - 1));
    rows_.erase(at(first + common), at(first + count));
    endRemoveRows();
  } else if (rows.size() > common) {
    beginInsertRows({}, row(first + common), row(first + rows.size() - 1));
    rows_.insert(at(first + common),
                 std::make_move_iterator(std::next(
                     rows.begin(), static_cast<std::ptrdiff_t>(common))),
                 std::make_move_iterator(rows.end()));
    endInsertRows();
  }
}

int StationListModel::rowCount(const QModelIndex& parent) const {
  return parent.isValid() ? 0 : static_cast<int>(rows_.size());
}

QVariant StationListModel::data(const QModelIndex& index, int role) const {
  if (not checkIndex(index, CheckIndexOption::IndexIsValid |
                                CheckIndexOption::ParentIsInvalid)) {
    return {};
  }
  const StationRow& row = rows_[static_cast<std::size_t>(index.row())];
  switch (role) {
    case SectionRole:
      return static_cast<int>(row.section);
    case SectionTitleRole:
      return section_title(row.section);
    case NameRole:
      return row.name;
    case IdRole:
      return row.id;
    case ProviderRole:
      return row.provider;
    case DetailRole:
      return row.detail;
    case ResolvedRole:
      return row.resolved;
    case FavoriteRole:
      return row.favorite;
    default:
      return {};
  }
}

QHash<int, QByteArray> StationListModel::roleNames() const {
  return {{SectionRole, "section"},   {SectionTitleRole, "sectionTitle"},
          {NameRole, "name"},         {IdRole, "stationId"},
          {ProviderRole, "provider"}, {DetailRole, "detail"},
          {ResolvedRole, "resolved"}, {FavoriteRole, "favorite"}};
}

// ---- StationSearch ----

StationSearch::StationSearch(StationSearchServices services, QObject* parent)
    : QObject{parent},
      services_{services},
      favorites_{services.settings.current().remembered.favorites},
      recents_{services.settings.current().remembered.recents} {
  QObject::connect(&services_.layers, &StationLayers::installed, this,
                   &StationSearch::rebuild_all);
  QObject::connect(&services_.query, &Query::unitsChanged, this,
                   &StationSearch::rebuild_all);
  QObject::connect(&services_.settings, &SettingsStore::changed, this,
                   &StationSearch::on_settings_changed);
  rebuild_all();
}

StationSearch::~StationSearch() = default;

void StationSearch::setText(const QString& text) {
  if (text == text_) {
    return;
  }
  text_ = text;
  Q_EMIT textChanged();
  rebuild_rows();
}

QStringList StationSearch::providerNames() {
  QStringList names{QStringLiteral("All providers")};
  for (const view::NetworkInfo& network : view::network_table) {
    names.push_back(to_qstring(network.label));
  }
  return names;
}

void StationSearch::setProviderIndex(int index) {
  if (index < 0 or index >= providerNames().size() or
      index == provider_index_) {
    return;
  }
  provider_index_ = index;
  Q_EMIT providerIndexChanged();
  rebuild_rows();
}

void StationSearch::on_settings_changed() {
  const auto& remembered = services_.settings.current().remembered;
  if (remembered.favorites == favorites_ and remembered.recents == recents_) {
    return;
  }
  favorites_ = remembered.favorites;
  recents_ = remembered.recents;
  rebuild_all();
}

int StationSearch::resultCount() const noexcept {
  return searching_ ? static_cast<int>(rows_.count(Section::Favorites) +
                                       rows_.count(Section::Results))
                    : 0;
}

StationRow StationSearch::row_of(StationRow::Section section,
                                 const view::StationRef& ref, bool matched,
                                 const std::optional<core::Location>& center,
                                 core::UnitSystem units) const {
  LookedUp found = look_up(services_.layers, ref);
  const bool resolved = found.at.has_value();
  QString detail;
  if (not resolved) {
    detail = QStringLiteral("Not in the current station list");
  } else if (matched) {
    detail = found.provider_label;
    if (center) {
      detail += QStringLiteral(" · ") +
                to_qstring(view::from_center(*center, *found.at, units));
    }
  }
  const std::optional<std::string> key = favorite_key(ref);
  return StationRow{.section = section,
                    .ref = ref,
                    .name = std::move(found.name),
                    .id = std::move(found.id),
                    .provider = std::move(found.provider),
                    .detail = std::move(detail),
                    .resolved = resolved,
                    .favorite = key and favorite_keys_.contains(*key)};
}

void StationSearch::rebuild_rows() {
  const std::string query = fold_for_search(text_.trimmed());
  searching_ = not query.empty();
  if (not searching_) {
    rows_.set_section(Section::Favorites, favorite_rows_);
    rows_.set_section(Section::Results, {});
    rows_.set_section(Section::Recents, recent_rows_);
    Q_EMIT rowsChanged();
    return;
  }
  const std::optional<core::Location> center =
      services_.camera.settled_view().transform(
          [](const view::CameraView& v) { return view::center_of(v.view); });
  const core::UnitSystem units = services_.query.unit_system();
  const auto row = [&](Section section, const view::SearchHit& hit) {
    return row_of(section, hit.entry->ref, true, center, units);
  };

  // The favorites that match, all of them, ranked as the results are.
  std::vector<StationRow> favorites;
  if (const std::size_t all = favorite_index_.entries().size(); all > 0) {
    const std::array<const view::SearchIndex*, 1> index{&favorite_index_};
    for (const view::SearchHit& hit : view::search(query, index, center, all)) {
      if (shown_by(provider_index_, hit.entry->ref)) {
        favorites.push_back(row(Section::Favorites, hit));
      }
    }
  }
  // The best other matches: as many more as there are favorites among
  // them, so that leaving those out still fills the limit.
  const std::vector<const view::SearchIndex*> indexes =
      indexes_of(services_.layers, provider_index_);
  std::vector<StationRow> results;
  results.reserve(view::search_limit);
  for (const view::SearchHit& hit : view::search(
           query, indexes, center, view::search_limit + favorites.size())) {
    if (results.size() == view::search_limit) {
      break;
    }
    const std::optional<std::string> key = favorite_key(hit.entry->ref);
    if (not(key and favorite_keys_.contains(*key))) {
      results.push_back(row(Section::Results, hit));
    }
  }
  rows_.set_section(Section::Favorites, std::move(favorites));
  rows_.set_section(Section::Results, std::move(results));
  rows_.set_section(Section::Recents, {});
  Q_EMIT rowsChanged();
}

void StationSearch::rebuild_all() {
  favorite_keys_.clear();
  for (const view::SavedStation& saved : favorites_) {
    favorite_keys_.insert(view::format_saved_station(saved));
  }
  const core::UnitSystem units = services_.query.unit_system();
  const auto rows_of = [&](Section section,
                           const std::vector<view::SavedStation>& list) {
    std::vector<StationRow> rows;
    rows.reserve(list.size());
    for (const view::SavedStation& saved : list) {
      rows.push_back(row_of(section, view::to_station_ref(saved), false,
                            std::nullopt, units));
    }
    return rows;
  };
  favorite_rows_ = rows_of(Section::Favorites, favorites_);
  recent_rows_ = rows_of(Section::Recents, recents_);
  std::vector<view::SearchEntry> entries;
  entries.reserve(favorites_.size());
  for (const view::SavedStation& saved : favorites_) {
    if (auto entry = entry_of(services_.layers, view::to_station_ref(saved))) {
      entries.push_back(*std::move(entry));
    }
  }
  favorite_index_ = view::SearchIndex{std::move(entries)};
  rebuild_rows();
}

const StationRow* StationSearch::row_at(int row) const {
  const std::vector<StationRow>& rows = rows_.rows();
  if (row < 0 or static_cast<std::size_t>(row) >= rows.size()) {
    return nullptr;
  }
  return &rows[static_cast<std::size_t>(row)];
}

void StationSearch::choose(int row) {
  if (const StationRow* chosen = row_at(row)) {
    // A copy: the selection's change rebuilds the rows (the recents).
    const view::StationRef ref = chosen->ref;
    services_.selection.select(ref, Selection::Reveal::fly_to);
  }
}

int StationSearch::toggleFavorite(int row, int current) {
  const StationRow* const chosen = row_at(row);
  if (chosen == nullptr) {
    return current;
  }
  // Copies: the toggle makes the rows again.
  const view::StationRef ref = chosen->ref;
  const std::optional<StationRow> kept = row_at(current) != nullptr
                                             ? std::optional{*row_at(current)}
                                             : std::nullopt;
  services_.favorites.toggle(ref);
  if (not kept) {
    return -1;
  }
  const std::vector<StationRow>& rows = rows_.rows();
  const auto index_of = [&](auto found) {
    return found == rows.end()
               ? std::optional<int>{}
               : std::optional{static_cast<int>(found - rows.begin())};
  };
  return index_of(std::ranges::find_if(rows,
                                       [&](const StationRow& r) {
                                         return r.section == kept->section and
                                                r.ref == kept->ref;
                                       }))
      .or_else([&] {
        return index_of(std::ranges::find(rows, kept->ref, &StationRow::ref));
      })
      .value_or(std::min(current, static_cast<int>(rows.size()) - 1));
}

}  // namespace mov::app

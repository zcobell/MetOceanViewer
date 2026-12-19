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
#include <cstddef>
#include <optional>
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

[[nodiscard]] QString section_token(StationRow::Section section) {
  switch (section) {
    case StationRow::Section::results:
      break;
    case StationRow::Section::favorites:
      return QStringLiteral("favorites");
    case StationRow::Section::recents:
      return QStringLiteral("recents");
  }
  return QStringLiteral("results");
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

void StationListModel::set(std::vector<StationRow> rows) {
  if (rows == rows_) {
    return;
  }
  beginResetModel();
  rows_ = std::move(rows);
  endResetModel();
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
      return section_token(row.section);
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
  return {{SectionRole, "section"},  {NameRole, "name"},
          {IdRole, "stationId"},     {ProviderRole, "provider"},
          {DetailRole, "detail"},    {ResolvedRole, "resolved"},
          {FavoriteRole, "favorite"}};
}

// ---- StationSearch ----

StationSearch::StationSearch(StationSearchServices services, QObject* parent)
    : QObject{parent},
      services_{services},
      favorites_{services.settings.current().remembered.favorites},
      recents_{services.settings.current().remembered.recents} {
  QObject::connect(&services_.layers, &StationLayers::installed, this,
                   &StationSearch::rebuild);
  QObject::connect(&services_.query, &Query::unitsChanged, this,
                   &StationSearch::rebuild);
  QObject::connect(&services_.settings, &SettingsStore::changed, this,
                   &StationSearch::on_settings_changed);
  rebuild();
}

StationSearch::~StationSearch() = default;

void StationSearch::setText(const QString& text) {
  if (text == text_) {
    return;
  }
  text_ = text;
  Q_EMIT textChanged();
  rebuild();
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
  rebuild();
}

void StationSearch::on_settings_changed() {
  const auto& remembered = services_.settings.current().remembered;
  if (remembered.favorites == favorites_ and remembered.recents == recents_) {
    return;
  }
  favorites_ = remembered.favorites;
  recents_ = remembered.recents;
  rebuild();
}

void StationSearch::rebuild() {
  const StationLayers& layers = services_.layers;
  const std::optional<core::Location> center =
      services_.camera.settled_view().transform(
          [](const view::CameraView& v) { return view::center_of(v.view); });
  const core::UnitSystem units = services_.query.unit_system();
  const auto row_of = [&](StationRow::Section section,
                          const view::StationRef& ref) {
    LookedUp found = look_up(layers, ref);
    const bool resolved = found.at.has_value();
    QString detail = found.provider_label;
    if (not resolved) {
      detail = QStringLiteral("Not in the current station list");
    } else if (section == StationRow::Section::results and center) {
      detail += QStringLiteral(" · ") +
                to_qstring(view::from_center(*center, *found.at, units));
    }
    return StationRow{.section = section,
                      .ref = ref,
                      .name = std::move(found.name),
                      .id = std::move(found.id),
                      .provider = std::move(found.provider),
                      .detail = std::move(detail),
                      .resolved = resolved,
                      .favorite = services_.favorites.contains(ref)};
  };

  std::vector<StationRow> rows;
  const std::string query = fold_for_search(text_.trimmed());
  const std::vector<const view::SearchIndex*> indexes =
      indexes_of(layers, provider_index_);
  for (const view::SearchHit& hit : view::search(query, indexes, center)) {
    rows.push_back(row_of(StationRow::Section::results, hit.entry->ref));
  }
  const int results = static_cast<int>(rows.size());
  for (const view::SavedStation& saved : favorites_) {
    rows.push_back(
        row_of(StationRow::Section::favorites, view::to_station_ref(saved)));
  }
  for (const view::SavedStation& saved : recents_) {
    rows.push_back(
        row_of(StationRow::Section::recents, view::to_station_ref(saved)));
  }
  rows_.set(std::move(rows));
  result_count_ = results;
  Q_EMIT rowsChanged();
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

void StationSearch::toggleFavorite(int row) {
  if (const StationRow* chosen = row_at(row)) {
    const view::StationRef ref = chosen->ref;
    services_.favorites.toggle(ref);
  }
}

}  // namespace mov::app

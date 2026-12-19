// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QAbstractListModel>
#include <QByteArray>
#include <QHash>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariant>
#include <cstdint>
#include <vector>

#include "mov/app/map_camera.hpp"
#include "mov/app/query.hpp"
#include "mov/app/saved_stations.hpp"
#include "mov/app/selection.hpp"
#include "mov/app/settings_store.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/view/saved_station.hpp"
#include "mov/view/station_ref.hpp"

namespace mov::app {

/// One row of the search list: a station with what QML shows of it.
struct StationRow {
  enum class Section : std::uint8_t { results, favorites, recents };

  Section section;
  view::StationRef ref;
  /// The station's name; its id when its catalog has no name for it or
  /// does not have it.
  QString name;
  QString id;
  /// The provider's token ("noaa_coops"): the badge's color.
  QString provider;
  /// The line under the name: the provider, and for a result where it
  /// lies from the map center; "Not in the current station list" for a
  /// favorite or recent no installed catalog has.
  QString detail;
  /// Whether an installed catalog has the station.
  bool resolved;
  bool favorite;
  friend bool operator==(const StationRow&, const StationRow&) = default;
};

/// The rows of StationSearch: results, then favorites, then recents.
/// Registered for QML by ui as the uncreatable type `StationListModel`.
/// GUI thread. Not final: QML's registration derives from it.
class StationListModel : public QAbstractListModel {
  Q_OBJECT

 public:
  enum Role : int {
    /// "results", "favorites" or "recents": the ListView's section.
    SectionRole = Qt::UserRole + 1,
    NameRole,
    /// QML's role name is `stationId`.
    IdRole,
    ProviderRole,
    DetailRole,
    ResolvedRole,
    FavoriteRole,
  };

  explicit StationListModel(QObject* parent = nullptr);
  StationListModel(const StationListModel&) = delete;
  StationListModel& operator=(const StationListModel&) = delete;
  StationListModel(StationListModel&&) = delete;
  StationListModel& operator=(StationListModel&&) = delete;
  ~StationListModel() override;

  /// Shows `rows` (a reset, unless they are the rows shown).
  void set(std::vector<StationRow> rows);
  [[nodiscard]] const std::vector<StationRow>& rows() const noexcept {
    return rows_;
  }

  [[nodiscard]] int rowCount(const QModelIndex& parent) const override;
  [[nodiscard]] QVariant data(const QModelIndex& index,
                              int role) const override;
  [[nodiscard]] QHash<int, QByteArray> roleNames() const override;

 private:
  std::vector<StationRow> rows_;
};

/// What StationSearch reads and changes; each must outlive it.
struct StationSearchServices {
  const StationLayers& layers;
  Selection& selection;
  /// The settled view's center orders ties and places each result.
  const MapCamera& camera;
  /// The session's units, for the distances.
  const Query& query;
  /// The favorites and recents lists.
  const SettingsStore& settings;
  Favorites& favorites;
};

/// Station search, with the favorites and recents under its results
/// (docs/gui-design.md §4.8). The text is folded (fold_for_search) and
/// ranked over the installed layers' search indexes (view::search), on the
/// GUI thread: G11 measured 2.2 ms at 40,000 keys for a one-letter query,
/// under §4.8's 4 ms. The rows follow the text, the provider filter, each
/// layer install, the units, and the favorites and recents lists; they
/// keep the map center of when they were made, so they do not move under
/// the user's keys while the map moves. QML chooses rows by index, which
/// is checked here (§4.2). Registered for QML by ui as the uncreatable type
/// `StationSearch`. GUI thread. Not final: QML's registration derives from
/// it.
class StationSearch : public QObject {
  Q_OBJECT
  /// What the user typed.
  Q_PROPERTY(QString text READ text WRITE setText NOTIFY textChanged FINAL)
  /// The provider filter's choices: all providers, then each catalog
  /// provider (view::network_table's order).
  Q_PROPERTY(QStringList providerNames READ providerNames CONSTANT FINAL)
  /// The chosen filter, an index into providerNames.
  Q_PROPERTY(int providerIndex READ providerIndex WRITE setProviderIndex NOTIFY
                 providerIndexChanged FINAL)
  Q_PROPERTY(mov::app::StationListModel* rows READ rows CONSTANT FINAL)
  /// The rows in the results section.
  Q_PROPERTY(int resultCount READ resultCount NOTIFY rowsChanged FINAL)

 public:
  explicit StationSearch(StationSearchServices services,
                         QObject* parent = nullptr);
  StationSearch(const StationSearch&) = delete;
  StationSearch& operator=(const StationSearch&) = delete;
  StationSearch(StationSearch&&) = delete;
  StationSearch& operator=(StationSearch&&) = delete;
  ~StationSearch() override;

  [[nodiscard]] const QString& text() const noexcept { return text_; }
  void setText(const QString& text);
  [[nodiscard]] static QStringList providerNames();
  [[nodiscard]] int providerIndex() const noexcept { return provider_index_; }
  /// An index outside providerNames is ignored.
  void setProviderIndex(int index);
  [[nodiscard]] StationListModel* rows() noexcept { return &rows_; }
  [[nodiscard]] int resultCount() const noexcept { return result_count_; }

  /// Selects `row`'s station and flies to it
  /// (Selection::select(ref, Reveal::fly_to)). An index that is not a row
  /// is ignored.
  Q_INVOKABLE void choose(int row);
  /// Adds `row`'s station to the favorites, or removes it. An index that
  /// is not a row is ignored.
  Q_INVOKABLE void toggleFavorite(int row);

 Q_SIGNALS:
  void textChanged();
  void providerIndexChanged();
  /// The rows were made again.
  void rowsChanged();

 private:
  /// Makes the rows again.
  void rebuild();
  /// rebuild() when a saved list changed (not for other settings).
  void on_settings_changed();
  [[nodiscard]] const StationRow* row_at(int row) const;

  StationSearchServices services_;
  QString text_;
  int provider_index_ = 0;
  StationListModel rows_;
  int result_count_ = 0;
  /// The lists the rows were made from.
  std::vector<view::SavedStation> favorites_;
  std::vector<view::SavedStation> recents_;
};

}  // namespace mov::app

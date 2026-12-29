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
#include <QtCore/QtTypes>
#include <array>
#include <cstddef>
#include <optional>
#include <string>
#include <unordered_set>
#include <vector>

#include "mov/app/compare_set.hpp"
#include "mov/app/display_setting.hpp"
#include "mov/app/layer_color.hpp"
#include "mov/app/map_camera.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/saved_stations.hpp"
#include "mov/app/selection.hpp"
#include "mov/app/settings_store.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/view/saved_station.hpp"
#include "mov/view/search.hpp"
#include "mov/view/search_scope.hpp"
#include "mov/view/station_ref.hpp"

namespace mov::app {

struct StationRow;

/// The rows of StationSearch, in three sections: favorites, then results,
/// then recents. StationSearch replaces each section on its own, in place
/// where the rows are the same length (dataChanged) and by inserts and
/// removals at its end, so the rows that stay keep their delegates.
/// Registered for QML by ui as the uncreatable type `StationListModel`.
/// GUI thread. Not final: QML's registration derives from it.
class StationListModel : public QAbstractListModel {
  Q_OBJECT

 public:
  /// A row's part of the list, in the list's order; QML reads it as
  /// `StationListModel.Favorites` and so on.
  enum class Section : quint8 { Favorites, Results, Recents };
  Q_ENUM(Section)

  enum Role : int {
    /// The row's Section.
    SectionRole = Qt::UserRole + 1,
    /// The heading over the row's section: "Favorites", "Stations" or
    /// "Recent". The ListView's section property.
    SectionTitleRole,
    NameRole,
    /// QML's role name is `stationId`.
    IdRole,
    /// The source's token (StationFacts::token): with layerColor, the
    /// badge's style (Tokens.sourceStyle).
    SourceRole,
    DetailRole,
    ResolvedRole,
    FavoriteRole,
    /// A project station's LayerColor (none for a catalog station).
    LayerColorRole,
  };

  explicit StationListModel(QObject* parent = nullptr);
  StationListModel(const StationListModel&) = delete;
  StationListModel& operator=(const StationListModel&) = delete;
  StationListModel(StationListModel&&) = delete;
  StationListModel& operator=(StationListModel&&) = delete;
  ~StationListModel() override;

  /// Shows `rows`, each of `section`, as that section.
  void set_section(Section section, std::vector<StationRow> rows);
  [[nodiscard]] const std::vector<StationRow>& rows() const noexcept {
    return rows_;
  }
  /// The rows of `section`.
  [[nodiscard]] std::size_t count(Section section) const noexcept {
    return counts_[static_cast<std::size_t>(section)];
  }

  [[nodiscard]] int rowCount(const QModelIndex& parent) const override;
  [[nodiscard]] QVariant data(const QModelIndex& index,
                              int role) const override;
  [[nodiscard]] QHash<int, QByteArray> roleNames() const override;

 private:
  /// Replaces the `count` rows at `first` with `rows`: the common length
  /// changes in place (dataChanged), the rest is inserted or removed.
  void replace(std::size_t first, std::size_t count,
               std::vector<StationRow> rows);

  std::vector<StationRow> rows_;
  /// Each section's rows, by Section.
  std::array<std::size_t, 3> counts_{};
};

/// One row of the search list: a station with what QML shows of it.
struct StationRow {
  using Section = StationListModel::Section;

  Section section;
  view::StationRef ref;
  /// The station's name; its id when its catalog has no name for it or
  /// does not have it.
  QString name;
  QString id;
  /// The source's token ("noaa_coops", or "project"): the badge's style.
  QString source;
  /// A project station's; none for a catalog station.
  LayerColor color;
  /// The line under the name, empty for none: for a match of the text (a
  /// result, or a favorite while there is text), the source and where it
  /// lies from the map center; "Not in the current station list" for a
  /// station no installed catalog has.
  QString detail;
  /// Whether an installed catalog, a project layer or the open session has the
  /// station.
  bool resolved;
  bool favorite;
  friend bool operator==(const StationRow&, const StationRow&) = default;
};

/// What StationSearch reads and changes; each must outlive it.
struct StationSearchServices {
  /// The catalogs and the project layers are searched. A favorite or a recent
  /// station of the open session, which they do not have, is named as there.
  StationSources stations;
  Selection& selection;
  CompareSet& compared;
  /// The settled view's center orders ties and places each result.
  const MapCamera& camera;
  /// The units, for the distances.
  const DisplaySetting& display;
  /// The favorites and recents lists.
  const SettingsStore& settings;
  Favorites& favorites;
};

/// Station search with the favorites and recents (docs/gui-design.md §4.8).
/// With an empty text the rows are every favorite, in the user's order, then
/// the recents. With text, folded (fold_for_search), they are the favorites
/// that match it, then the best other matches (results) of the installed
/// catalogs and the project layers, each ranked by view::search; the source
/// filter (view::SearchScope: all, a provider, the projects; decision 109)
/// limits both. On the GUI thread, measured at 40,000 keys with 500 favorites
/// under §4.8's 4 ms (bench_station_search.cpp). The favorite and recent rows
/// and the favorites' search entries are made only when their inputs change: a
/// layer install or a project layers' change, the units, or the favorites and
/// recents lists. The rows keep the map center of when they were made, so they
/// do not move under the user's keys while the map moves. QML chooses rows by
/// index, which is checked here (§4.2). Registered for QML by ui as the
/// uncreatable type `StationSearch`. GUI thread. Not final: QML's registration
/// derives from it.
class StationSearch : public QObject {
  Q_OBJECT
  /// What the user typed.
  Q_PROPERTY(QString text READ text WRITE setText NOTIFY textChanged FINAL)
  /// The source filter's choices (view::search_scopes): all, each
  /// catalog provider, the projects.
  Q_PROPERTY(QStringList scopeNames READ scopeNames CONSTANT FINAL)
  /// The chosen filter, an index into scopeNames.
  Q_PROPERTY(int scopeIndex READ scopeIndex WRITE setScopeIndex NOTIFY
                 scopeIndexChanged FINAL)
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
  [[nodiscard]] static QStringList scopeNames();
  [[nodiscard]] int scopeIndex() const;
  /// An index outside scopeNames is ignored.
  void setScopeIndex(int index);
  [[nodiscard]] const view::SearchScope& scope() const noexcept {
    return scope_;
  }
  [[nodiscard]] StationListModel* rows() noexcept { return &rows_; }
  /// The rows that match the text: its favorites and results.
  [[nodiscard]] int resultCount() const noexcept;

  /// Selects `row`'s station and flies to it
  /// (Selection::select(ref, Reveal::fly_to)). An index that is not a row
  /// is ignored.
  Q_INVOKABLE void choose(int row);
  /// Puts `row`'s station into the compare set (CompareSet::add), and leaves
  /// the selection and the rows. An index that is not a row is ignored.
  Q_INVOKABLE void addToCompare(int row);
  /// Adds `row`'s station to the favorites, or removes it, which moves it
  /// in or out of the favorites; returns where the station of row
  /// `current` (the keys' row) is afterwards: in its section if it is
  /// still there, else in another, else the row at its index (-1 for
  /// none). An index that is not a row is ignored.
  Q_INVOKABLE int toggleFavorite(int row, int current = -1);

 Q_SIGNALS:
  void textChanged();
  void scopeIndexChanged();
  /// The rows were made again.
  void rowsChanged();

 private:
  /// Shows the rows for the text and the filter, from the saved rows made
  /// by rebuild_all().
  void rebuild_rows();
  /// Makes the favorite and recent rows and the favorites' entries again,
  /// then rebuild_rows(): a layer, the units or a saved list changed.
  void rebuild_all();
  /// rebuild_all() when a saved list changed (not for other settings).
  void on_settings_changed();
  /// A row of `ref`; `matched` gives it the line of a match of the text.
  [[nodiscard]] StationRow row_of(StationRow::Section section,
                                  const view::StationRef& ref, bool matched,
                                  const std::optional<core::Location>& center,
                                  core::UnitSystem units) const;
  [[nodiscard]] const StationRow* row_at(int row) const;

  StationSearchServices services_;
  QString text_;
  view::SearchScope scope_ = view::AllStations{};
  /// Whether the rows are matches of the text (it folds to something).
  bool searching_ = false;
  StationListModel rows_;
  /// The lists the saved rows were made from.
  std::vector<view::SavedStation> favorites_;
  std::vector<view::SavedStation> recents_;
  /// favorites_ as format_saved_station has them: a row's star, and the
  /// results that are favorites.
  std::unordered_set<std::string> favorite_keys_;
  /// The rows of every favorite and recent, for an empty text.
  std::vector<StationRow> favorite_rows_;
  std::vector<StationRow> recent_rows_;
  /// The favorites an installed catalog has, as search compares them.
  view::SearchIndex favorite_index_;
};

}  // namespace mov::app

// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QObject>
#include <QString>
#include <optional>

#include "mov/app/compare_set.hpp"
#include "mov/app/geo_point.hpp"
#include "mov/app/station_facts.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/station.hpp"
#include "mov/view/compare_slot.hpp"
#include "mov/view/station_ref.hpp"

namespace mov::app {

class MapPointer;
class Selection;

/// A station the map marks with a ring and a label (docs/gui-design.md
/// §5.5), as QML reads it. `shown` is false when there is none: nothing is
/// selected or hovered, or the station is not in an installed catalog (a
/// refresh dropped it); the other fields are then empty. Registered for
/// QML by ui as the value type `stationMark`.
struct StationMark {
  Q_GADGET
  Q_PROPERTY(bool shown MEMBER shown FINAL)
  /// Where the station is: the label's coordinate.
  Q_PROPERTY(mov::app::GeoPoint at MEMBER at FINAL)
  /// Its name, or its id when the catalog has no name.
  Q_PROPERTY(QString name MEMBER name FINAL)
  /// The ring's source: a GeoJSON FeatureCollection of the one point, or
  /// of none when not shown. A compared station's point has its letter
  /// (view::compare_feature).
  Q_PROPERTY(QString geojson MEMBER geojson FINAL)

 public:
  bool shown = false;
  GeoPoint at;
  QString name;
  QString geojson = no_features();

  /// The empty FeatureCollection: a source the map can hold before there
  /// is a station.
  [[nodiscard]] static QString no_features();
  /// The mark of a station named `name` at `location`, with the slot it has
  /// in the compare set, if any.
  [[nodiscard]] static StationMark of(core::Location location, QString name,
                                      std::optional<view::CompareSlot> slot);

  friend bool operator==(const StationMark&, const StationMark&) = default;
};

/// The selected and hovered stations' marks (docs/gui-design.md §5.5), the
/// two ring sources and the two labels, and the compared stations'
/// (docs/chart-design.md §7.3), one source. They follow the selection, the
/// pointer, the compare set, each catalog install (a station may leave or
/// come back) and each change of the project layers.
///
/// Every member is marked, one whose row is hidden too: the mark says that the
/// station is in the set, and under which letter. A member that no installed
/// catalog and no project layer holds has no place, so no mark until it has
/// one.
/// The hovered mark is not shown while the hovered station is the selected
/// one, so a station has at most one label. When the selection asks to be
/// revealed (Selection::revealRequested), flyRequested() carries the
/// station's position to the map. A catalog station whose provider has no
/// layer yet (the startup: a favorite or recent chosen before its catalog
/// loaded, docs/gui-design.md §5.5) waits: that provider's first install
/// flies to it if it has the station, and ends the wait either way; another
/// selection ends it too. A station an installed layer lacks does not wait. It
/// also gives the map its accessible description, the stations drawn in view
/// and the selected one's name (view::map_description), which follows the
/// counts too. Registered for QML by ui as the uncreatable type `MapMarks`. GUI
/// thread. Not final: QML's registration derives from it.
class MapMarks : public QObject {
  Q_OBJECT
  Q_PROPERTY(
      mov::app::StationMark selected READ selected NOTIFY selectedChanged FINAL)
  Q_PROPERTY(
      mov::app::StationMark hovered READ hovered NOTIFY hoveredChanged FINAL)
  /// The compared stations' source: a GeoJSON FeatureCollection of one point
  /// a member, with the properties of view::compare_feature. In slot order,
  /// but the highlighted member's last, which the map draws on top.
  Q_PROPERTY(QString compared READ compared NOTIFY comparedChanged FINAL)
  Q_PROPERTY(QString mapDescription READ mapDescription NOTIFY
                 mapDescriptionChanged FINAL)

 public:
  /// Each reference must outlive the marks.
  MapMarks(const Selection& selection, const MapPointer& pointer,
           const CompareSet& compared, StationSources sources,
           QObject* parent = nullptr);
  MapMarks(const MapMarks&) = delete;
  MapMarks& operator=(const MapMarks&) = delete;
  MapMarks(MapMarks&&) = delete;
  MapMarks& operator=(MapMarks&&) = delete;
  ~MapMarks() override;

  [[nodiscard]] const StationMark& selected() const noexcept {
    return selected_;
  }
  [[nodiscard]] const StationMark& hovered() const noexcept { return hovered_; }
  [[nodiscard]] const QString& compared() const noexcept { return compared_; }
  [[nodiscard]] const QString& mapDescription() const noexcept {
    return map_description_;
  }

  /// Marks member `id` as the highlighted one, or none. The id of a member
  /// that has left marks nothing, whoever joins later.
  ///
  /// Nothing in the app calls it yet: which member is highlighted is the
  /// compare set's to say (docs/chart-design.md §6.3), from C26 on.
  void set_highlighted(std::optional<MemberId> id);

 Q_SIGNALS:
  void selectedChanged();
  void hoveredChanged();
  void comparedChanged();
  void mapDescriptionChanged();
  /// The map flies to `to`, the selected station (§5.5).
  void flyRequested(mov::app::GeoPoint to);

 private:
  /// Works out every mark again.
  void update();
  /// The selected and the hovered station's, and the map's description.
  void update_rings();
  void update_compared();
  /// P's layer was installed: a reveal waiting for P flies, or ends.
  void on_installed(core::DataSource source);
  /// The mark of `ref` (facts_of): not shown for no station, and for one that
  /// neither an installed catalog nor a project layer holds.
  [[nodiscard]] StationMark mark_of(
      const std::optional<view::StationRef>& ref) const;

  const Selection& selection_;
  const MapPointer& pointer_;
  const CompareSet& set_;
  StationSources sources_;
  std::optional<MemberId> highlighted_;
  StationMark selected_;
  StationMark hovered_;
  QString compared_ = StationMark::no_features();
  /// The provider whose install a reveal of the selection waits for.
  std::optional<core::DataSource> reveal_waits_for_;
  QString map_description_;
};

}  // namespace mov::app

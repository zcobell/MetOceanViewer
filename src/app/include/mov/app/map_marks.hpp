// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QJsonObject>
#include <QObject>
#include <QString>
#include <optional>

#include "mov/app/compare_set.hpp"
#include "mov/app/geo_point.hpp"
#include "mov/app/station_facts.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/station.hpp"
#include "mov/view/compare_slot.hpp"
#include "mov/view/hwm_ref.hpp"
#include "mov/view/station_ref.hpp"

namespace mov::app {

class MapCamera;
class MapPointer;
class Selection;

/// A station or a high-water mark that the map marks with a ring and a label,
/// as QML reads it. `shown` is false when there is none: nothing is selected or
/// hovered, or the station is not in an installed catalog (a refresh dropped
/// it); the other fields are then empty. Registered for QML by ui as the value
/// type `stationMark`.
struct StationMark {
  Q_GADGET
  Q_PROPERTY(bool shown MEMBER shown FINAL)
  /// Where the station is: the label's coordinate.
  Q_PROPERTY(mov::app::GeoPoint at MEMBER at FINAL)
  /// Its name, or its id when the catalog has no name; of a high-water mark its
  /// number and its error ("Mark 74 · +0.55 m", hwm_words::label).
  Q_PROPERTY(QString name MEMBER name FINAL)
  /// The ring's source: a GeoJSON FeatureCollection of the one point, or
  /// of none when not shown. A compared station's point has its letter
  /// (view::compare_feature). The selected one's has, while others lie on it,
  /// what its catalog's feature has (its types), by which the map draws its
  /// disc on top of theirs.
  Q_PROPERTY(QString geojson MEMBER geojson FINAL)
  /// The selected one's: how many other stations and marks lie on its marker
  /// (view::markers_here), of those drawn. 0 for the hovered one.
  Q_PROPERTY(int more MEMBER more FINAL)
  /// "2 more stations here" (view::more_here); empty without any.
  Q_PROPERTY(QString others READ others FINAL)

 public:
  bool shown = false;
  GeoPoint at;
  QString name;
  QString geojson = no_features();
  int more = 0;
  /// The high-water marks among them.
  int more_marks = 0;

  [[nodiscard]] QString others() const;
  /// The empty FeatureCollection: a source the map can hold before there
  /// is a station.
  [[nodiscard]] static QString no_features();
  /// The mark of a station named `name` at `location`, with the slot it has
  /// in the compare set, if any. Its feature has `properties` too.
  [[nodiscard]] static StationMark of(core::Location location, QString name,
                                      std::optional<view::CompareSlot> slot,
                                      QJsonObject properties = {});

  friend bool operator==(const StationMark&, const StationMark&) = default;
};

/// What the map is told of single stations, worked out again when the
/// selection, the pointer, the compare set, its highlighted member or the
/// project layers change, at each catalog install (a station may leave or
/// come back), and once the map settles or shows other types (which stations
/// lie on the selected one):
///
/// - **The selected and the hovered station or high-water mark**: a ring source
///   and a label each. The hovered one's is not shown while it is the selected
///   one, or lies on it: its label would hide the selected one's, which counts
///   it.
/// - **The compared stations** (docs/chart-design.md §7.3): one source. Every
///   member is marked, one whose row, network or project layer is hidden too:
///   the mark says that the station is in the set, and under which letter. A
///   member that no installed catalog and no project layer holds has no place,
///   so no mark until it has one.
/// - **Where to fly** when the selection asks to be revealed
///   (Selection::revealRequested): flyRequested(). A catalog station whose
///   provider has no layer yet (the startup: a favorite or recent chosen before
///   its catalog loaded, §5.5) waits: that provider's first install flies to it
///   if it has the station, and ends the wait either way; another selection
///   ends it too. A station an installed layer lacks does not wait.
/// - **The map's accessible description**: the stations drawn in view and the
///   selected one's name (view::map_description). It follows the counts too.
///
/// Registered for QML by ui as the uncreatable type `MapMarks`. GUI thread. Not
/// final: QML's registration derives from it.
class MapMarks : public QObject {
  Q_OBJECT
  Q_PROPERTY(
      mov::app::StationMark selected READ selected NOTIFY selectedChanged FINAL)
  Q_PROPERTY(
      mov::app::StationMark hovered READ hovered NOTIFY hoveredChanged FINAL)
  /// The compared stations' source: a GeoJSON FeatureCollection of one point
  /// a member, with the properties of view::compare_feature, in slot order.
  Q_PROPERTY(QString compared READ compared NOTIFY comparedChanged FINAL)
  Q_PROPERTY(QString mapDescription READ mapDescription NOTIFY
                 mapDescriptionChanged FINAL)

 public:
  /// Each reference must outlive the marks.
  MapMarks(const Selection& selection, const MapPointer& pointer,
           const CompareSet& compared, StationSources sources,
           const MapCamera& camera, QObject* parent = nullptr);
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
  /// The ring and label about `what`, a station's feature with `properties`:
  /// not shown for nothing, and for what neither an installed catalog nor a
  /// project layer holds.
  [[nodiscard]] StationMark mark_of(const std::optional<view::Selected>& what,
                                    const QJsonObject& properties = {}) const;
  [[nodiscard]] StationMark about_station(const view::StationRef& ref,
                                          const QJsonObject& properties) const;
  /// With the class of the high-water mark (view::hwm_feature), by which the
  /// ring has the size of its disc.
  [[nodiscard]] StationMark about_mark(const view::HwmRef& ref) const;

  const Selection& selection_;
  const MapPointer& pointer_;
  const CompareSet& set_;
  StationSources sources_;
  const MapCamera& camera_;
  StationMark selected_;
  StationMark hovered_;
  QString compared_ = StationMark::no_features();
  /// The provider whose install a reveal of the selection waits for.
  std::optional<core::DataSource> reveal_waits_for_;
  QString map_description_;
};

}  // namespace mov::app

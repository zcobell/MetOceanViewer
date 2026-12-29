// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/map_marks.hpp"

#include <QByteArray>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QObject>
#include <QString>
#include <algorithm>
#include <chrono>
#include <concepts>
#include <cstddef>
#include <optional>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "mov/app/chart_color.hpp"
#include "mov/app/compare_set.hpp"
#include "mov/app/compared_marks.hpp"
#include "mov/app/drawn_stations.hpp"
#include "mov/app/map_camera.hpp"
#include "mov/app/map_pointer.hpp"
#include "mov/app/mark_words.hpp"
#include "mov/app/project_layer.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/provider_layer.hpp"
#include "mov/app/saved_answers.hpp"
#include "mov/app/selection.hpp"
#include "mov/app/station_facts.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/app/to_qstring.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/hwm.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/provider/station_type.hpp"
#include "mov/core/station.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/view/compare_feature.hpp"
#include "mov/view/compare_slot.hpp"
#include "mov/view/map_description.hpp"
#include "mov/view/mark_payload.hpp"
#include "mov/view/mark_ref.hpp"
#include "mov/view/pick.hpp"
#include "mov/view/project_payload.hpp"
#include "mov/view/ring_step.hpp"
#include "mov/view/station_payload.hpp"
#include "mov/view/station_ref.hpp"

namespace mov::app {

namespace {

/// The provider whose first layer `ref`'s reveal waits for: its catalog
/// provider while that provider has no layer installed; none for a
/// project station, or when the layer is there (and lacks the station).
[[nodiscard]] std::optional<core::DataSource> uninstalled_source_of(
    const StationLayers& layers, const view::StationRef& ref) {
  return std::visit(
      core::Overloaded{
          [&layers]<io::CatalogProvider P>(
              const view::CatalogRef<P>&) -> std::optional<core::DataSource> {
            if (layers.layer<P>()) {
              return std::nullopt;
            }
            return P::source;
          },
          [](const view::ProjectStationRef&)
              -> std::optional<core::DataSource> { return std::nullopt; }},
      ref);
}

[[nodiscard]] QJsonObject point_feature(core::Location at,
                                        const QJsonObject& properties) {
  // Qt writes a double in the shortest text that reads back as the same one.
  return {{QStringLiteral("type"), QStringLiteral("Feature")},
          {QStringLiteral("geometry"),
           QJsonObject{{QStringLiteral("type"), QStringLiteral("Point")},
                       {QStringLiteral("coordinates"),
                        QJsonArray{at.lon(), at.lat()}}}},
          {QStringLiteral("properties"), properties}};
}

/// The properties of `ref`'s feature in its catalog's source
/// (view::BuiltPayload), by which the station layers' filters and paint draw
/// it; none for a project station.
[[nodiscard]] QJsonObject drawn_properties(const StationLayers& layers,
                                           const view::StationRef& ref) {
  return std::visit(
      core::Overloaded{
          [&layers]<io::CatalogProvider P>(const view::CatalogRef<P>& r) {
            QJsonObject properties;
            const SharedLayer<P>& layer = layers.layer<P>();
            const auto* const entry =
                layer ? layer->catalog->find(r.id) : nullptr;
            if (entry == nullptr) {
              return properties;
            }
            const core::TypeSet types = core::station_types(entry->caps);
            for (const core::StationType type : core::station_types_of<P>()) {
              if (types.contains(type)) {
                properties.insert(to_qstring(core::to_token(type)), true);
              }
            }
            if constexpr (std::same_as<P, core::provider::Usgs>) {
              if (not core::usgs_site_current(
                      entry->caps, std::chrono::floor<std::chrono::days>(
                                       layer->catalog->header().generated))) {
                properties.insert(to_qstring(view::active_property), false);
              }
            }
            return properties;
          },
          [](const view::ProjectStationRef&) { return QJsonObject{}; }},
      ref);
}

/// Adds to `properties` how wide the rings are that `ref` stands in, where
/// several layers have a station (view::nest_rings).
[[nodiscard]] QJsonObject with_nest(QJsonObject properties,
                                    const ProjectLayerListModel& projects,
                                    const view::StationRef& ref) {
  const auto* const station = std::get_if<view::ProjectStationRef>(&ref);
  const view::RingStep widest =
      station != nullptr
          ? view::ring_of(projects.rings(station->layer), station->station)
                .widest
          : view::RingStep{};
  if (widest != view::RingStep{}) {
    properties.insert(to_qstring(view::project_feature::widest),
                      static_cast<int>(widest.index()));
  }
  return properties;
}

[[nodiscard]] QString collection_of(const QJsonArray& features) {
  if (features.isEmpty()) {
    return StationMark::no_features();
  }
  const QJsonObject collection{
      {QStringLiteral("type"), QStringLiteral("FeatureCollection")},
      {QStringLiteral("features"), features}};
  return QString::fromUtf8(
      QJsonDocument{collection}.toJson(QJsonDocument::Compact));
}

}  // namespace

QString StationMark::no_features() {
  return QStringLiteral(R"({"type":"FeatureCollection","features":[]})");
}

StationMark StationMark::of(core::Location location, QString name,
                            std::optional<view::CompareSlot> slot,
                            QJsonObject properties) {
  if (slot) {
    properties.insert(to_qstring(view::compare_feature::letter),
                      letter_of(*slot));
  }
  return StationMark{
      .shown = true,
      .at = GeoPoint{.lat = location.lat(), .lon = location.lon()},
      .name = std::move(name),
      .geojson = collection_of({point_feature(location, properties)})};
}

MapMarks::MapMarks(const Selection& selection, const MapPointer& pointer,
                   const CompareSet& compared, StationSources sources,
                   const MapCamera& camera, QObject* parent)
    : QObject{parent},
      selection_{selection},
      pointer_{pointer},
      set_{compared},
      sources_{sources},
      camera_{camera} {
  QObject::connect(&selection_, &Selection::changed, this, [this] {
    reveal_waits_for_.reset();  // another station: its reveal, if any, follows
    update_rings();
  });
  QObject::connect(&pointer_, &MapPointer::hoveredChanged, this,
                   &MapMarks::update_rings);
  QObject::connect(&set_, &CompareSet::added, this, &MapMarks::update);
  QObject::connect(&set_, &CompareSet::removed, this, &MapMarks::update);
  QObject::connect(&set_, &CompareSet::highlightedChanged, this,
                   &MapMarks::update_compared);
  QObject::connect(&sources_.catalogs, &StationLayers::installed, this,
                   &MapMarks::on_installed);
  QObject::connect(&sources_.catalogs, &StationLayers::shownChanged, this,
                   &MapMarks::update_rings);
  QObject::connect(&camera_, &MapCamera::settled, this,
                   &MapMarks::update_rings);
  QObject::connect(&sources_.catalogs, &StationLayers::countsChanged, this,
                   &MapMarks::update_rings);
  QObject::connect(&sources_.projects, &ProjectLayerListModel::layersChanged,
                   this, &MapMarks::update);
  // A high-water mark's label tells its error.
  QObject::connect(&sources_.projects, &ProjectLayerListModel::unitsChanged,
                   this, &MapMarks::update_rings);
  if (sources_.answers != nullptr) {
    QObject::connect(sources_.answers, &SavedAnswers::replaced, this,
                     &MapMarks::update);
  }
  // Selection::select emits changed() before revealRequested(), and both
  // connections are direct, so update_rings() has already made selected_ the
  // revealed station's mark (and ended an earlier wait). A catalog station
  // with no mark waits only while its provider has no layer yet (the
  // startup): a layer that lacks it has nothing to fly to, and a later
  // refresh must not move the map from where the user took it. A project
  // station has its mark as soon as it can be selected, so it never waits.
  QObject::connect(&selection_, &Selection::revealRequested, this, [this] {
    if (selected_.shown) {
      Q_EMIT flyRequested(selected_.at);
    } else if (const auto ref = selection_.station()) {
      reveal_waits_for_ = uninstalled_source_of(sources_.catalogs, *ref);
    }
  });
  update();
}

MapMarks::~MapMarks() = default;

StationMark MapMarks::mark_of(const std::optional<view::StationRef>& ref,
                              const QJsonObject& properties) const {
  if (not ref) {
    return StationMark{};
  }
  StationFacts facts = facts_of(sources_, *ref);
  if (not facts.at) {
    return StationMark{};
  }
  return StationMark::of(*facts.at, std::move(facts.name), set_.slot_of(*ref),
                         with_nest(properties, sources_.projects, *ref));
}

StationMark MapMarks::mark_of(const view::MarkRef& ref) const {
  const MarkLayer* const layer = sources_.projects.marks(ref);
  if (layer == nullptr) {
    return StationMark{};
  }
  const core::HighWaterMark& mark = layer->data()->content.marks[ref.mark];
  const std::string_view category =
      view::mark_feature::category(layer->payload().categories()[ref.mark]);
  return StationMark::of(
      mark.location,
      mark_words::label(QLocale{}, ref.mark, mark,
                        core::units_of(sources_.projects.units()).length),
      std::nullopt, {{to_qstring(category), true}});
}

void MapMarks::on_installed(core::DataSource source) {
  update();
  if (reveal_waits_for_ != source) {
    return;
  }
  reveal_waits_for_.reset();
  if (selected_.shown) {
    Q_EMIT flyRequested(selected_.at);
  }
}

void MapMarks::update_compared() {
  QJsonArray features;
  for (const ComparedMark& mark : compared_marks(set_, sources_)) {
    const QJsonObject properties{
        {to_qstring(view::compare_feature::letter), letter_of(mark.slot)},
        {to_qstring(view::compare_feature::highlighted),
         mark.id == set_.highlighted()},
        {to_qstring(view::compare_feature::level),
         static_cast<int>(mark.level)}};
    features.append(point_feature(
        mark.at, with_nest(properties, sources_.projects, mark.station)));
  }
  QString compared = collection_of(features);
  if (compared != compared_) {
    compared_ = std::move(compared);
    Q_EMIT comparedChanged();
  }
}

void MapMarks::update() {
  update_compared();
  update_rings();
}

void MapMarks::update_rings() {
  const std::optional<view::StationRef> selected_ref = selection_.station();
  const std::optional<view::MarkRef> selected_mark = selection_.mark();
  const std::optional<view::StationRef> hovered_ref =
      view::selected_station(pointer_.hovered());
  const std::optional<view::MarkRef> hovered_mark =
      view::selected_mark(pointer_.hovered());
  // The selected station itself among them.
  const std::vector<view::StationHere> here =
      selected_ref ? stations_here(camera_, sources_, *selected_ref)
                   : std::vector<view::StationHere>{};
  // With others on it, its own disc is drawn on top of theirs.
  StationMark selected =
      selected_mark
          ? mark_of(*selected_mark)
          : mark_of(selected_ref,
                    selected_ref and here.size() > 1
                        ? drawn_properties(sources_.catalogs, *selected_ref)
                        : QJsonObject{});
  selected.more = std::max(static_cast<int>(here.size()) - 1, 0);
  const bool on_selected =
      pointer_.hovered() == selection_.current() or
      (hovered_ref and
       std::ranges::contains(here, *hovered_ref, &view::StationHere::ref));
  StationMark hovered = on_selected    ? StationMark{}
                        : hovered_mark ? mark_of(*hovered_mark)
                                       : mark_of(hovered_ref);
  if (selected != selected_) {
    selected_ = std::move(selected);
    Q_EMIT selectedChanged();
  }
  if (hovered != hovered_) {
    hovered_ = std::move(hovered);
    Q_EMIT hoveredChanged();
  }
  const QByteArray name = selected_.name.toUtf8();
  QString description = to_qstring(view::map_description(
      sources_.catalogs.drawn_in_view(),
      selected_.shown
          ? std::optional{std::string_view{
                name.constData(), static_cast<std::size_t>(name.size())}}
          : std::nullopt,
      static_cast<std::size_t>(selected_.more)));
  if (description != map_description_) {
    map_description_ = std::move(description);
    Q_EMIT mapDescriptionChanged();
  }
}

}  // namespace mov::app

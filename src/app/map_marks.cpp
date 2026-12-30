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
#include <iterator>
#include <optional>
#include <ranges>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "mov/app/chart_color.hpp"
#include "mov/app/compare_set.hpp"
#include "mov/app/compared_marks.hpp"
#include "mov/app/drawn_stations.hpp"
#include "mov/app/hover.hpp"
#include "mov/app/hwm_words.hpp"
#include "mov/app/map_camera.hpp"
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
#include "mov/io/geojson.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/view/compare_feature.hpp"
#include "mov/view/compare_slot.hpp"
#include "mov/view/hwm_payload.hpp"
#include "mov/view/hwm_ref.hpp"
#include "mov/view/map_description.hpp"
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

[[nodiscard]] view::MoreHere more_of(const StationMark& mark) {
  return {.stations = static_cast<std::size_t>(mark.more - mark.more_marks),
          .marks = static_cast<std::size_t>(mark.more_marks)};
}

}  // namespace

QString StationMark::no_features() {
  return QStringLiteral(R"({"type":"FeatureCollection","features":[]})");
}

QString StationMark::others() const {
  return to_qstring(view::more_here(more_of(*this)));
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

MapMarks::MapMarks(const Selection& selection, const Hover& hover,
                   const CompareSet& compared, StationSources sources,
                   const MapCamera& camera, QObject* parent)
    : QObject{parent},
      selection_{selection},
      hover_{hover},
      set_{compared},
      sources_{sources},
      camera_{camera} {
  QObject::connect(&selection_, &Selection::changed, this, [this] {
    reveal_waits_for_.reset();  // another station: its reveal, if any, follows
    update_rings();
  });
  QObject::connect(&hover_, &Hover::changed, this, &MapMarks::update_rings);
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

StationMark MapMarks::mark_of(const std::optional<view::Selected>& what,
                              const QJsonObject& properties) const {
  if (not what) {
    return StationMark{};
  }
  return std::visit(
      core::Overloaded{
          [&](const view::StationRef& station) {
            return about_station(station, properties);
          },
          [this](const view::HwmRef& mark) { return about_mark(mark); }},
      *what);
}

StationMark MapMarks::about_station(const view::StationRef& ref,
                                    const QJsonObject& properties) const {
  StationFacts facts = facts_of(sources_, ref);
  if (not facts.at) {
    return StationMark{};
  }
  return StationMark::of(*facts.at, std::move(facts.name), set_.slot_of(ref),
                         with_nest(properties, sources_.projects, ref));
}

StationMark MapMarks::about_mark(const view::HwmRef& ref) const {
  const std::optional<HwmAt> found = sources_.projects.mark(ref);
  if (not found) {
    return StationMark{};
  }
  const io::PropertyName layer = view::project_property(ref.layer);
  return StationMark::of(
      found->mark->location,
      hwm_words::label(QLocale{}, ref.mark, *found->mark,
                       core::units_of(sources_.projects.units()).length),
      std::nullopt,
      // As in the source of all marks, so that the map can draw its disc too.
      {{to_qstring(view::hwm_feature::category(found->category)), true},
       {to_qstring(layer.view()), true}});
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
  const std::optional<view::Selected>& what = selection_.current();
  // The selected one itself among them.
  const std::vector<view::MarkerHere> here =
      what ? markers_here(camera_, sources_, *what)
           : std::vector<view::MarkerHere>{};
  // With others on it, a station's own disc is drawn on top of theirs.
  const std::optional<view::StationRef> station = selection_.station();
  StationMark selected =
      mark_of(what, station and here.size() > 1
                        ? drawn_properties(sources_.catalogs, *station)
                        : QJsonObject{});
  // Not const: a filter finds its first element as it is asked for it.
  auto others = here | std::views::filter([&what](const auto& other) {
                  return other.what != *what;
                });
  selected.more = static_cast<int>(std::ranges::distance(others));
  selected.more_marks =
      static_cast<int>(std::ranges::count_if(others, [](const auto& other) {
        return std::holds_alternative<view::HwmRef>(other.what);
      }));
  const bool on_selected =
      hover_.current() == what or
      (hover_.current() and
       std::ranges::contains(here, *hover_.current(), &view::MarkerHere::what));
  StationMark hovered = on_selected ? StationMark{} : mark_of(hover_.current());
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
      more_of(selected_)));
  if (description != map_description_) {
    map_description_ = std::move(description);
    Q_EMIT mapDescriptionChanged();
  }
}

}  // namespace mov::app

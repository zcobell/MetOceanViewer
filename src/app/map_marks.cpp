// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/map_marks.hpp"

#include <QByteArray>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLatin1Char>
#include <QObject>
#include <QString>
#include <cstddef>
#include <optional>
#include <string_view>
#include <utility>
#include <variant>

#include "mov/app/compare_set.hpp"
#include "mov/app/map_pointer.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/provider_layer.hpp"
#include "mov/app/selection.hpp"
#include "mov/app/station_facts.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/station.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/view/compare_feature.hpp"
#include "mov/view/compare_slot.hpp"
#include "mov/view/map_description.hpp"
#include "mov/view/query_state.hpp"
#include "mov/view/station_ref.hpp"

namespace mov::app {

namespace {

[[nodiscard]] QString to_qstring(std::string_view text) {
  return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

/// The provider of a catalog station; nullopt for a project station.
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

[[nodiscard]] QString letter_of(view::CompareSlot slot) {
  return QString{QLatin1Char{slot.letter()}};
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
                            std::optional<view::CompareSlot> slot) {
  QJsonObject properties;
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
                   QObject* parent)
    : QObject{parent},
      selection_{selection},
      pointer_{pointer},
      set_{compared},
      sources_{sources} {
  QObject::connect(&selection_, &Selection::changed, this, [this] {
    reveal_waits_for_.reset();  // another station: its reveal, if any, follows
    update_rings();
  });
  QObject::connect(&pointer_, &MapPointer::hoveredChanged, this,
                   &MapMarks::update_rings);
  QObject::connect(&set_, &CompareSet::added, this, &MapMarks::update);
  QObject::connect(&set_, &CompareSet::removed, this, &MapMarks::update);
  QObject::connect(&sources_.catalogs, &StationLayers::installed, this,
                   &MapMarks::on_installed);
  QObject::connect(&sources_.catalogs, &StationLayers::countsChanged, this,
                   &MapMarks::update_rings);
  QObject::connect(&sources_.projects, &ProjectLayerListModel::layersChanged,
                   this, &MapMarks::update);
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
    } else if (const auto& ref = selection_.current()) {
      reveal_waits_for_ = uninstalled_source_of(sources_.catalogs, *ref);
    }
  });
  update();
}

MapMarks::~MapMarks() = default;

StationMark MapMarks::mark_of(
    const std::optional<view::StationRef>& ref) const {
  if (not ref) {
    return StationMark{};
  }
  StationFacts facts = facts_of(sources_, *ref);
  if (not facts.at) {
    return StationMark{};
  }
  return StationMark::of(*facts.at, std::move(facts.name), set_.slot_of(*ref));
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

void MapMarks::set_highlighted(std::optional<MemberId> id) {
  highlighted_ = id;
  update_compared();
}

void MapMarks::update_compared() {
  QJsonArray features;
  std::optional<QJsonObject> highlighted;
  for (const std::optional<Member>& member : set_.members()) {
    if (not member) {
      continue;
    }
    const std::optional<view::CompareSlot> slot = set_.slot_of(member->id);
    const std::optional<core::Location> at =
        facts_of(sources_, view::station_of(member->choice)).at;
    if (not slot or not at) {
      continue;
    }
    const bool is_highlighted = member->id == highlighted_;
    QJsonObject feature = point_feature(
        *at,
        {{to_qstring(view::compare_feature::letter), letter_of(*slot)},
         {to_qstring(view::compare_feature::highlighted), is_highlighted}});
    if (is_highlighted) {
      highlighted = std::move(feature);
    } else {
      features.append(std::move(feature));
    }
  }
  if (highlighted) {
    features.append(*std::move(highlighted));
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
  StationMark selected = mark_of(selection_.current());
  const std::optional<view::StationRef>& hovered_ref = pointer_.hovered();
  StationMark hovered = hovered_ref == selection_.current()
                            ? StationMark{}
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
          : std::nullopt));
  if (description != map_description_) {
    map_description_ = std::move(description);
    Q_EMIT mapDescriptionChanged();
  }
}

}  // namespace mov::app

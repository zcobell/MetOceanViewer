// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/project_layer_list_model.hpp"

#include <QAbstractListModel>
#include <QByteArray>
#include <QHash>
#include <QList>
#include <QLocale>
#include <QModelIndex>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariant>
#include <QVariantList>
#include <QVariantMap>
#include <algorithm>
#include <cstddef>
#include <expected>
#include <iterator>
#include <memory>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "mov/app/hwm_legend.hpp"
#include "mov/app/layer_color.hpp"
#include "mov/app/layer_key.hpp"
#include "mov/app/layer_words.hpp"
#include "mov/app/list_row.hpp"
#include "mov/app/project_layer.hpp"
#include "mov/app/to_list.hpp"
#include "mov/app/to_qstring.hpp"
#include "mov/core/filter_map.hpp"
#include "mov/core/hwm.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/series_settings.hpp"
#include "mov/core/shared.hpp"
#include "mov/core/station.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/io/geojson.hpp"
#include "mov/view/hwm_payload.hpp"
#include "mov/view/hwm_plot.hpp"
#include "mov/view/hwm_ref.hpp"
#include "mov/view/layer_color.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/line_style.hpp"
#include "mov/view/nested_rings.hpp"
#include "mov/view/palette.hpp"
#include "mov/view/project_payload.hpp"
#include "mov/view/project_summary.hpp"
#include "mov/view/ring_step.hpp"
#include "mov/view/station_settings.hpp"

namespace mov::app {

namespace {

/// The color of a layer's stations; none for a layer of marks.
[[nodiscard]] LayerColor color_of(const StationLayer* stations) {
  return stations != nullptr ? LayerColor{stations->set().color} : LayerColor{};
}

/// The legend of a layer of marks; none for a layer of stations.
[[nodiscard]] QList<HwmLegendRow> legend(const QLocale& locale,
                                         const ProjectLayer& layer,
                                         core::UnitSystem units) {
  return std::visit(
      core::Overloaded{
          [](const StationLayer&) { return QList<HwmLegendRow>{}; },
          [&](const HwmLayer& marks) {
            return legend_of(locale, marks.payload(),
                             core::units_of(units).length);
          }},
      layer.content);
}

[[nodiscard]] view::LineStyle line_of(const StationLayer* stations) {
  return stations != nullptr ? stations->set().line : view::LineStyle::solid;
}

[[nodiscard]] bool is_model(const StationLayer* stations) {
  return stations != nullptr and stations->set().role == view::LayerRole::model;
}

/// The roles that only a layer of stations gives a value of its own.
[[nodiscard]] QVariant of_stations(const StationLayer* stations, int role) {
  switch (role) {
    case ProjectLayerListModel::LayerColorRole:
      return QVariant::fromValue(color_of(stations));
    case ProjectLayerListModel::LineStyleRole:
      return static_cast<int>(line_of(stations));
    case ProjectLayerListModel::OnlyPredictionsRole:
      return stations != nullptr and only_predictions(*stations);
    case ProjectLayerListModel::HasStationsRole:
      return stations != nullptr;
    case ProjectLayerListModel::IsModelRole:
      return is_model(stations);
    default:
      return {};
  }
}

/// How the rings of `layers` nest, one for each.
[[nodiscard]] std::vector<view::LayerRings> nested(
    std::span<const ProjectLayer> layers) {
  // The layers whose stations are drawn, and each one's row.
  std::vector<const view::ProjectPayload*> drawn;
  std::vector<std::size_t> rows;
  // A loop: two lists of the same layers.
  for (std::size_t row = 0; row < layers.size(); ++row) {
    // A layer of marks has no station: a mark is a disc, with no ring to nest.
    const StationLayer* const stations =
        layers[row].shown ? stations_of(layers[row]) : nullptr;
    if (stations != nullptr) {
      drawn.push_back(&stations->data()->payload);
      rows.push_back(row);
    }
  }
  std::vector<view::LayerRings> of_drawn = view::nest_rings(drawn);
  std::vector<view::LayerRings> rings(layers.size());
  for (std::size_t i = 0; i < rows.size(); ++i) {
    rings[rows[i]] = std::move(of_drawn[i]);
  }
  return rings;
}

/// The one source of all stations of `layers`, whose rings nest as `rings`.
[[nodiscard]] QString source_of(std::span<const ProjectLayer> layers,
                                std::span<const view::LayerRings> rings) {
  const std::vector<view::SourceLayer> stations = core::filter_map(
      std::views::zip(layers, rings),
      [](const auto& row) -> std::optional<view::SourceLayer> {
        const auto& [layer, of_layer] = row;
        // The marks have a source of their own (marks_source_of).
        const StationLayer* const drawn = stations_of(layer);
        return drawn != nullptr
                   ? std::optional{view::SourceLayer{
                         .payload = &drawn->data()->payload, .rings = of_layer}}
                   : std::nullopt;
      });
  return QString::fromStdString(view::project_source(stations));
}

[[nodiscard]] QString marks_source_of(std::span<const ProjectLayer> layers) {
  return QString::fromStdString(view::hwm_source(core::filter_map(
      layers,
      [](const ProjectLayer& layer) -> std::optional<const view::HwmPayload*> {
        const HwmLayer* const marks = marks_of(layer);
        return marks != nullptr ? std::optional{&marks->payload()}
                                : std::nullopt;
      })));
}

}  // namespace

PreparedLayers::PreparedLayers(std::vector<ProjectLayer> layers)
    : layers_{std::move(layers)},
      rings_{nested(layers_)},
      geojson_{source_of(layers_, rings_)},
      hwm_geojson_{marks_source_of(layers_)} {}

ProjectLayerListModel::ProjectLayerListModel(QObject* parent)
    : QAbstractListModel{parent} {}

ProjectLayerListModel::~ProjectLayerListModel() = default;

int ProjectLayerListModel::rowCount(const QModelIndex& parent) const {
  return parent.isValid() ? 0 : count();
}

QVariant ProjectLayerListModel::data(const QModelIndex& index, int role) const {
  if (not is_row_of(*this, index)) {
    return {};
  }
  const ProjectLayer& layer =
      now_.layers_[static_cast<std::size_t>(index.row())];
  const StationLayer* const stations = stations_of(layer);
  const QLocale locale;
  switch (role) {
    case NameRole:
      return layer.name;
    case DetailRole:
      return layer_words::row_line(locale, layer, units_);
    case FactsRole:
      return layer_words::facts(locale, layer);
    case CoveredRole:
      return layer_words::covered(locale, rings(layer.id));
    case SpokenRole:
      return layer_words::spoken(locale, layer, units_, rings(layer.id));
    case LayerKeyRole:
      return QVariant::fromValue(LayerKey{layer.id});
    case ShownRole:
      return layer.shown;
    case CanZoomRole:
      return bounds_of(layer).has_value();
    case ShiftRole:
      return layer_words::menu_shift(locale, layer, units_);
    case LegendRole:
      return QVariant::fromValue(legend(locale, layer, units_));
    default:
      return of_stations(stations, role);
  }
}

QHash<int, QByteArray> ProjectLayerListModel::roleNames() const {
  return {{NameRole, "name"},
          {DetailRole, "detail"},
          {FactsRole, "facts"},
          {CoveredRole, "covered"},
          {SpokenRole, "spoken"},
          {LayerKeyRole, "layerKey"},
          {LayerColorRole, "layerColor"},
          {LineStyleRole, "lineStyle"},
          {OnlyPredictionsRole, "onlyPredictions"},
          {ShownRole, "shown"},
          {CanZoomRole, "canZoom"},
          {HasStationsRole, "hasStations"},
          {IsModelRole, "isModel"},
          {ShiftRole, "shift"},
          {LegendRole, "legend"}};
}

view::LayerId ProjectLayerListModel::reserve_id() noexcept {
  return view::LayerId{next_id_++};
}

std::vector<view::LayerId> ProjectLayerListModel::reserve_ids(
    std::size_t count) {
  std::vector<view::LayerId> ids;
  ids.reserve(count);
  std::generate_n(std::back_inserter(ids), count,
                  [this] { return reserve_id(); });
  return ids;
}

PreparedLayers ProjectLayerListModel::replace(PreparedLayers next) {
  source_.withdraw();
  hwm_source_.withdraw();
  beginResetModel();
  PreparedLayers before = std::exchange(now_, std::move(next));
  endResetModel();
  Q_EMIT countChanged();
  Q_EMIT geoJsonChanged();
  Q_EMIT hwmGeoJsonChanged();
  Q_EMIT replaced();
  Q_EMIT layersChanged();
  return before;
}

view::PaletteSlot ProjectLayerListModel::next_color() const {
  return view::next_palette_slot(core::filter_map(
      now_.layers_,
      [](const ProjectLayer& layer) -> std::optional<view::PaletteSlot> {
        return std::visit(
            core::Overloaded{
                [](const StationLayer& stations) {
                  const auto* const slot =
                      std::get_if<view::PaletteSlot>(&stations.set().color);
                  return slot != nullptr ? std::optional{*slot} : std::nullopt;
                },
                // Its colors are its classes'.
                [](const HwmLayer&) {
                  return std::optional<view::PaletteSlot>{};
                }},
            layer.content);
      }));
}

void ProjectLayerListModel::append(ProjectLayer layer) {
  const int row = count();
  beginInsertRows({}, row, row);
  now_.layers_.push_back(std::move(layer));
  // The rows answer with their rings as soon as they are there.
  const bool other = nest();
  endInsertRows();
  tell_rings(other);
  Q_EMIT countChanged();
  rejoin_source_of(now_.layers_.back());
  Q_EMIT layersChanged();
}

void ProjectLayerListModel::add(QString name, StationLayer layer) {
  const view::LayerId id = layer.id();
  std::string source = name.toStdString();
  append(ProjectLayer{.id = id,
                      .name = std::move(name),
                      .source = std::move(source),
                      .shown = true,
                      .content = std::move(layer)});
}

void ProjectLayerListModel::add(QString name, HwmLayer layer) {
  const view::LayerId id = layer.id();
  std::string source = name.toStdString();
  append(ProjectLayer{.id = id,
                      .name = std::move(name),
                      .source = std::move(source),
                      .shown = true,
                      .content = std::move(layer)});
}

void ProjectLayerListModel::add(QString name,
                                std::shared_ptr<const StationContent> data) {
  core::SeriesSettings::Fields as_read =
      core::SeriesSettings::as_read(data->table->schema()).fields();
  add(std::move(name),
      StationLayer::make(std::move(data), view::LayerRole::observations,
                         next_color(), view::LineStyle::solid,
                         std::move(as_read))
          .value());
}

void ProjectLayerListModel::remove(int row) {
  const ProjectLayer* const layer = at(row);
  if (layer == nullptr) {
    return;
  }
  const view::LayerId id = layer->id;
  rejoin_source_of(*layer);  // on the next turn, without it
  beginRemoveRows({}, row, row);
  now_.layers_.erase(now_.layers_.begin() + row);
  const bool other = nest();
  endRemoveRows();
  tell_rings(other);
  Q_EMIT countChanged();
  Q_EMIT removed(id);
  Q_EMIT layersChanged();
}

void ProjectLayerListModel::setShown(int row, bool shown) {
  ProjectLayer* const layer = at(row);
  if (layer == nullptr or layer->shown == shown) {
    return;
  }
  layer->shown = shown;
  if (nest()) {
    source_.ask();
    tell_rings(true);
  }
  tell_row(row, {ShownRole});
  Q_EMIT layersChanged();
}

void ProjectLayerListModel::rename(const LayerKey& layer, const QString& name) {
  const int row = row_of(layer);
  ProjectLayer* const named = at(row);
  QString trimmed = name.trimmed();
  if (named == nullptr or trimmed.isEmpty() or named->name == trimmed) {
    return;
  }
  named->name = std::move(trimmed);
  tell_row(row, {NameRole});
  Q_EMIT layersChanged();
}

QString ProjectLayerListModel::nameOf(const LayerKey& layer) const {
  const ProjectLayer* const named = at(row_of(layer));
  return named != nullptr ? named->name : QString{};
}

void ProjectLayerListModel::setPaletteSlot(int row, int slot) {
  const auto made =
      slot >= 0 ? view::PaletteSlot::make(static_cast<std::size_t>(slot))
                : std::nullopt;
  if (made) {
    set_color(row, *made);
  }
}

void ProjectLayerListModel::setOwnColor(int row, const QString& color) {
  if (const auto own = view::parse_own_color(color.toStdString())) {
    set_color(row, *own);
  }
}

void ProjectLayerListModel::set_color(int row, view::LayerColor color) {
  StationLayer* const stations = stations_at(row);
  if (stations == nullptr or stations->set().color == color) {
    return;
  }
  stations->set_color(color);
  tell_row(row, {LayerColorRole});
  Q_EMIT layersChanged();
}

void ProjectLayerListModel::setLineStyle(int row, int style) {
  const auto line = style >= 0
                        ? view::line_style_at(static_cast<std::size_t>(style))
                        : std::nullopt;
  StationLayer* const stations = stations_at(row);
  if (not line or stations == nullptr or stations->set().line == *line) {
    return;
  }
  stations->set_line(*line);
  tell_row(row, {LineStyleRole});
  Q_EMIT lineStyleChanged(stations->id());
}

void ProjectLayerListModel::setModel(int row, bool model) {
  const view::LayerRole role =
      model ? view::LayerRole::model : view::LayerRole::observations;
  StationLayer* const stations = stations_at(row);
  if (stations == nullptr or stations->set().role == role) {
    return;
  }
  stations->set_role(role);
  tell_row(row, {DetailRole, SpokenRole, IsModelRole});
  Q_EMIT settingsChanged(stations->id());
}

std::expected<void, core::SettingsError> ProjectLayerListModel::set_series(
    view::LayerId layer, core::SeriesSettings::Fields series) {
  const int row = row_of(layer);
  StationLayer* const stations = stations_at(row);
  if (stations == nullptr) {
    return {};
  }
  const core::SeriesSettings before = stations->set().series;
  auto done = stations->set_series(std::move(series));
  if (done and stations->set().series != before) {
    tell_row(row, {DetailRole, FactsRole, SpokenRole, OnlyPredictionsRole,
                   ShiftRole});
    Q_EMIT settingsChanged(layer);
  }
  return done;
}

void ProjectLayerListModel::set_classes(view::LayerId layer,
                                        const core::ErrorClasses& classes) {
  if (HwmLayer* const marks = marks_in(layer)) {
    marks->set_classes(classes);
  }
}

void ProjectLayerListModel::set_payload(
    const core::Shared<view::HwmPayload>& sorted) {
  const view::LayerId id = sorted->layer();
  HwmLayer* const marks = marks_in(id);
  if (marks == nullptr or not marks->set_payload(sorted)) {
    return;
  }
  // Now, not on the next turn: the legend changes in this one.
  hwm_source_.run();
  tell_row(row_of(id), {LegendRole});
  Q_EMIT layersChanged();
}

bool ProjectLayerListModel::give_up_classes(view::LayerId layer,
                                            const core::ErrorClasses& classes) {
  HwmLayer* const marks = marks_in(layer);
  if (marks == nullptr or marks->classes() != classes) {
    return false;
  }
  marks->keep_payload_classes();
  return true;
}

void ProjectLayerListModel::set_plot_settings(
    view::LayerId layer, const view::HwmPlotSettings& settings) {
  HwmLayer* const marks = marks_in(layer);
  if (marks == nullptr or marks->plot_settings() == settings) {
    return;
  }
  marks->set_plot_settings(settings);
  Q_EMIT plotSettingsChanged(layer);
}

void ProjectLayerListModel::set_units(core::UnitSystem units) {
  if (units_ == units) {
    return;
  }
  units_ = units;
  if (count() > 0) {
    Q_EMIT dataChanged(index(0), index(count() - 1),
                       {DetailRole, SpokenRole, ShiftRole, LegendRole});
  }
  Q_EMIT unitsChanged();
}

void ProjectLayerListModel::tell_rings(bool changed) {
  if (changed and count() > 0) {
    Q_EMIT dataChanged(index(0), index(count() - 1), {CoveredRole, SpokenRole});
  }
}

void ProjectLayerListModel::tell_row(int row, const QList<int>& roles) {
  const QModelIndex changed = index(row);
  Q_EMIT dataChanged(changed, changed, roles);
}

bool ProjectLayerListModel::nest() {
  std::vector<view::LayerRings> rings = nested(now_.layers_);
  const bool changed = rings != now_.rings_;
  now_.rings_ = std::move(rings);
  return changed;
}

void ProjectLayerListModel::zoomTo(int row) {
  const ProjectLayer* const layer = at(row);
  const std::optional<view::GeoBounds> box =
      layer != nullptr ? bounds_of(*layer) : std::nullopt;
  if (not box) {
    return;
  }
  Q_EMIT zoomRequested(
      GeoPoint{.lat = box->south_west.lat(), .lon = box->south_west.lon()},
      GeoPoint{.lat = box->north_east.lat(), .lon = box->north_east.lon()});
}

QVariantList ProjectLayerListModel::mapLayers() const {
  return to_list(core::filter_map(
      now_.layers_, [](const ProjectLayer& layer) -> std::optional<QVariant> {
        namespace key = view::project_map_layer;
        return std::visit(
            core::Overloaded{
                [&layer](const StationLayer& stations) {
                  const io::PropertyName name =
                      view::project_property(layer.id);
                  return std::optional<QVariant>{QVariantMap{
                      {to_qstring(key::property), to_qstring(name.view())},
                      {to_qstring(key::color),
                       QVariant::fromValue(LayerColor{stations.set().color})},
                      {to_qstring(key::shown), layer.shown}}};
                },
                [](const HwmLayer&) {  // in shownMarks
                  return std::optional<QVariant>{};
                }},
            layer.content);
      }));
}

QStringList ProjectLayerListModel::shownMarks() const {
  return to_list(core::filter_map(
      now_.layers_, [](const ProjectLayer& layer) -> std::optional<QString> {
        if (not layer.shown or marks_of(layer) == nullptr) {
          return std::nullopt;
        }
        const io::PropertyName name = view::project_property(layer.id);
        return to_qstring(name.view());
      }));
}

std::optional<HwmAt> ProjectLayerListModel::mark(
    const view::HwmRef& ref) const noexcept {
  const HwmLayer* const layer = marks(LayerKey{ref.layer});
  if (layer == nullptr or ref.mark >= layer->data()->content.marks.size()) {
    return std::nullopt;
  }
  return HwmAt{.mark = &layer->data()->content.marks[ref.mark],
               .category = layer->payload().categories()[ref.mark],
               .layer = layer};
}

const HwmLayer* ProjectLayerListModel::marks(
    const LayerKey& key) const noexcept {
  const ProjectLayer* const layer = at(row_of(key));
  return layer != nullptr ? marks_of(*layer) : nullptr;
}

const ProjectLayer* ProjectLayerListModel::find(
    view::LayerId id) const noexcept {
  const auto found = std::ranges::find(now_.layers_, id, &ProjectLayer::id);
  return found == now_.layers_.end() ? nullptr : &*found;
}

const core::FileStation* ProjectLayerListModel::station(
    const view::ProjectStationRef& ref) const noexcept {
  const ProjectLayer* const layer = find(ref.layer);
  const StationLayer* const stations =
      layer != nullptr ? stations_of(*layer) : nullptr;
  if (stations == nullptr or ref.station >= stations->data()->table->size()) {
    return nullptr;
  }
  return &stations->data()->table->station(core::StationIndex{ref.station});
}

view::LineStyle ProjectLayerListModel::line_style(
    const view::StationRef& ref) const noexcept {
  const auto* const place = std::get_if<view::ProjectStationRef>(&ref);
  const ProjectLayer* const layer =
      place != nullptr ? find(place->layer) : nullptr;
  return line_of(layer != nullptr ? stations_of(*layer) : nullptr);
}

std::span<const view::RingPlace> ProjectLayerListModel::rings(
    view::LayerId layer) const noexcept {
  const int row = row_of(layer);
  return row >= 0 ? std::span<const view::RingPlace>{now_.rings_[static_cast<
                        std::size_t>(row)]}
                  : std::span<const view::RingPlace>{};
}

const ProjectLayer* ProjectLayerListModel::at(int row) const noexcept {
  if (row < 0 or row >= count()) {
    return nullptr;
  }
  return &now_.layers_[static_cast<std::size_t>(row)];
}

ProjectLayer* ProjectLayerListModel::at(int row) noexcept {
  if (row < 0 or row >= count()) {
    return nullptr;
  }
  return &now_.layers_[static_cast<std::size_t>(row)];
}

StationLayer* ProjectLayerListModel::stations_at(int row) noexcept {
  ProjectLayer* const layer = at(row);
  return layer != nullptr ? std::get_if<StationLayer>(&layer->content)
                          : nullptr;
}

HwmLayer* ProjectLayerListModel::marks_in(view::LayerId id) noexcept {
  ProjectLayer* const layer = at(row_of(id));
  return layer != nullptr ? std::get_if<HwmLayer>(&layer->content) : nullptr;
}

int ProjectLayerListModel::row_of(const LayerKey& key) const noexcept {
  const auto found =
      std::ranges::find(now_.layers_, key.id(), &ProjectLayer::id);
  return found != now_.layers_.end()
             ? static_cast<int>(found - now_.layers_.begin())
             : -1;
}

void ProjectLayerListModel::rejoin_source_of(const ProjectLayer& layer) {
  std::visit(core::Overloaded{[this](const StationLayer&) { source_.ask(); },
                              [this](const HwmLayer&) { hwm_source_.ask(); }},
             layer.content);
}

void ProjectLayerListModel::join_marks() {
  now_.hwm_geojson_ = marks_source_of(now_.layers_);
  Q_EMIT hwmGeoJsonChanged();
}

void ProjectLayerListModel::join_source() {
  now_.geojson_ = source_of(now_.layers_, now_.rings_);
  Q_EMIT geoJsonChanged();
}

}  // namespace mov::app

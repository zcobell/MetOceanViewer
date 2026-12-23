// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/project_layer_list_model.hpp"

#include <QAbstractListModel>
#include <QByteArray>
#include <QDateTime>
#include <QHash>
#include <QLocale>
#include <QMetaObject>
#include <QModelIndex>
#include <QObject>
#include <QString>
#include <QTimeZone>
#include <QVariant>
#include <QVariantList>
#include <QVariantMap>
#include <algorithm>
#include <cstddef>
#include <memory>
#include <optional>
#include <ranges>
#include <string_view>
#include <utility>
#include <vector>

#include "mov/core/station.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/io/geojson.hpp"
#include "mov/view/palette.hpp"
#include "mov/view/project_payload.hpp"
#include "mov/view/project_summary.hpp"

namespace mov::app {

namespace {

[[nodiscard]] QString to_qstring(std::string_view text) {
  return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

[[nodiscard]] QDateTime utc(core::Time t) {
  return QDateTime::fromMSecsSinceEpoch(t.time_since_epoch().count(),
                                        QTimeZone::UTC);
}

/// "Jul 1 – Jul 3, 2015", "Dec 30, 2014 – Jan 2, 2015", "Jul 1, 2015".
[[nodiscard]] QString span_text(const QLocale& locale,
                                const view::TimeSpan& span) {
  const QDateTime first = utc(span.first);
  const QDateTime last = utc(span.last);
  const QString with_year = QStringLiteral("MMM d, yyyy");
  if (first.date() == last.date()) {
    return locale.toString(first, with_year);
  }
  const QString start = locale.toString(
      first, first.date().year() == last.date().year() ? QStringLiteral("MMM d")
                                                       : with_year);
  return QStringLiteral("%1 – %2").arg(start, locale.toString(last, with_year));
}

/// The Data row's line: "12 stations · Jul 1 – Jul 3, 2015".
[[nodiscard]] QString detail_text(const view::ProjectSummary& summary) {
  const QLocale locale;
  QString text = summary.stations == 1
                     ? QStringLiteral("1 station")
                     : QStringLiteral("%1 stations")
                           .arg(locale.toString(
                               static_cast<qulonglong>(summary.stations)));
  if (summary.span) {
    text += QStringLiteral(" · ") + span_text(locale, *summary.span);
  }
  return text;
}

}  // namespace

ProjectLayerListModel::ProjectLayerListModel(QObject* parent)
    : QAbstractListModel{parent},
      geojson_{to_qstring(view::project_source({}))} {}

ProjectLayerListModel::~ProjectLayerListModel() = default;

int ProjectLayerListModel::rowCount(const QModelIndex& parent) const {
  return parent.isValid() ? 0 : count();
}

QVariant ProjectLayerListModel::data(const QModelIndex& index, int role) const {
  if (not checkIndex(index, CheckIndexOption::IndexIsValid |
                                CheckIndexOption::ParentIsInvalid)) {
    return {};
  }
  const ProjectLayer& layer = layers_[static_cast<std::size_t>(index.row())];
  switch (role) {
    case NameRole:
      return layer.data->name;
    case DetailRole:
      return detail_text(layer.data->summary);
    case SlotRole:
      return static_cast<int>(layer.slot.index());
    case ShownRole:
      return layer.shown;
    case CanZoomRole:
      return layer.data->summary.bounds.has_value();
    default:
      return {};
  }
}

QHash<int, QByteArray> ProjectLayerListModel::roleNames() const {
  return {{NameRole, "name"},
          {DetailRole, "detail"},
          {SlotRole, "paletteSlot"},
          {ShownRole, "shown"},
          {CanZoomRole, "canZoom"}};
}

view::LayerId ProjectLayerListModel::reserve_id() noexcept {
  return view::LayerId{next_id_++};
}

void ProjectLayerListModel::add(view::LayerId id,
                                std::shared_ptr<const ProjectLayerData> data) {
  const std::vector<view::PaletteSlot> in_use =
      core::to_vector(layers_ | std::views::transform(&ProjectLayer::slot));
  const int row = count();
  beginInsertRows({}, row, row);
  layers_.push_back(ProjectLayer{.id = id,
                                 .slot = view::next_palette_slot(in_use),
                                 .shown = true,
                                 .data = std::move(data)});
  endInsertRows();
  Q_EMIT countChanged();
  rejoin_source();
  Q_EMIT layersChanged();
}

void ProjectLayerListModel::remove(int row) {
  const ProjectLayer* const layer = at(row);
  if (layer == nullptr) {
    return;
  }
  const view::LayerId id = layer->id;
  beginRemoveRows({}, row, row);
  layers_.erase(layers_.begin() + row);
  endRemoveRows();
  Q_EMIT countChanged();
  rejoin_source();
  Q_EMIT removed(id);
  Q_EMIT layersChanged();
}

void ProjectLayerListModel::setShown(int row, bool shown) {
  const ProjectLayer* const layer = at(row);
  if (layer == nullptr or layer->shown == shown) {
    return;
  }
  layers_[static_cast<std::size_t>(row)].shown = shown;
  const QModelIndex changed_row = index(row);
  Q_EMIT dataChanged(changed_row, changed_row, {ShownRole});
  Q_EMIT layersChanged();
}

void ProjectLayerListModel::zoomTo(int row) {
  const ProjectLayer* const layer = at(row);
  if (layer == nullptr or not layer->data->summary.bounds) {
    return;
  }
  const view::GeoBounds& box = *layer->data->summary.bounds;
  Q_EMIT zoomRequested(
      GeoPoint{.lat = box.south_west.lat(), .lon = box.south_west.lon()},
      GeoPoint{.lat = box.north_east.lat(), .lon = box.north_east.lon()});
}

QVariantList ProjectLayerListModel::mapLayers() const {
  QVariantList out;
  out.reserve(count());
  for (const ProjectLayer& layer : layers_) {
    const io::PropertyName name = view::project_property(layer.id);
    namespace key = view::project_map_layer;
    out.push_back(QVariantMap{
        {to_qstring(key::property), to_qstring(name.view())},
        {to_qstring(key::slot), static_cast<int>(layer.slot.index())},
        {to_qstring(key::shown), layer.shown}});
  }
  return out;
}

const ProjectLayer* ProjectLayerListModel::find(
    view::LayerId id) const noexcept {
  const auto found = std::ranges::find(layers_, id, &ProjectLayer::id);
  return found == layers_.end() ? nullptr : &*found;
}

const core::FileStation* ProjectLayerListModel::station(
    const view::ProjectStationRef& ref) const noexcept {
  const ProjectLayer* const layer = find(ref.layer);
  if (layer == nullptr or ref.station >= layer->data->table->size()) {
    return nullptr;
  }
  return &layer->data->table->station(core::StationIndex{ref.station});
}

const ProjectLayer* ProjectLayerListModel::at(int row) const noexcept {
  if (row < 0 or row >= count()) {
    return nullptr;
  }
  return &layers_[static_cast<std::size_t>(row)];
}

void ProjectLayerListModel::rejoin_source() {
  if (join_due_) {
    return;
  }
  join_due_ = true;
  QMetaObject::invokeMethod(this, &ProjectLayerListModel::join_source,
                            Qt::QueuedConnection);
}

void ProjectLayerListModel::join_source() {
  join_due_ = false;
  const std::vector<const view::ProjectPayload*> payloads = core::to_vector(
      layers_ | std::views::transform([](const ProjectLayer& layer) {
        return &layer.data->payload;
      }));
  geojson_ = QString::fromStdString(view::project_source(payloads));
  Q_EMIT geoJsonChanged();
}

}  // namespace mov::app

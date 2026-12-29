// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/edited_series.hpp"

#include <QString>
#include <QStringList>
#include <cstddef>
#include <optional>
#include <ranges>
#include <utility>

#include "mov/app/layer_key.hpp"
#include "mov/app/project_layer.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/to_list.hpp"
#include "mov/app/to_qstring.hpp"
#include "mov/core/meta.hpp"
#include "mov/core/station_table.hpp"
#include "mov/view/series_display.hpp"
#include "mov/view/series_settings.hpp"

namespace mov::app {

bool EditedSeries::open(const LayerKey& layer) {
  const ProjectLayer* const found =
      layer.id() ? layers_->find(*layer.id()) : nullptr;
  if (found == nullptr or stations_of(*found) == nullptr) {
    return false;
  }
  id_ = layer.id();
  column_ = 0;
  return true;
}

void EditedSeries::close() noexcept {
  id_.reset();
  column_ = 0;
}

bool EditedSeries::choose(int column) {
  const StationLayer* const of = stations();
  if (of == nullptr or column < 0 or
      std::cmp_greater_equal(column, of->data()->table->schema().size()) or
      std::cmp_equal(column, column_)) {
    return false;
  }
  column_ = static_cast<std::size_t>(column);
  return true;
}

const StationLayer* EditedSeries::stations() const {
  const ProjectLayer* const layer = id_ ? layers_->find(*id_) : nullptr;
  return layer != nullptr ? stations_of(*layer) : nullptr;
}

QString EditedSeries::layer_name() const {
  const ProjectLayer* const layer = id_ ? layers_->find(*id_) : nullptr;
  return layer != nullptr ? layer->name : QString{};
}

const core::SeriesMeta* EditedSeries::file() const {
  const StationLayer* const of = stations();
  // A file can have no series at all.
  return of != nullptr and column_ < of->data()->table->schema().size()
             ? &of->data()->table->schema()[column_]
             : nullptr;
}

QStringList EditedSeries::names() const {
  const StationLayer* const of = stations();
  if (of == nullptr) {
    return {};
  }
  return to_list(
      view::stated_schema(of->data()->table->schema(), of->set().series) |
      std::views::transform([](const core::SeriesMeta& meta) {
        return to_qstring(view::quantity_title(meta));
      }));
}

QString EditedSeries::named(std::size_t column, const QString& words) const {
  return column == column_
             ? words
             : QStringLiteral("%1: %2").arg(
                   names().value(static_cast<qsizetype>(column)), words);
}

QString EditedSeries::named(const view::SettingsError& error,
                            const QString& words) const {
  return error.column ? named(error.column->value(), words) : words;
}

}  // namespace mov::app

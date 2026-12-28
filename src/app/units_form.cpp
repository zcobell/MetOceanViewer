// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/units_form.hpp"

#include <QObject>
#include <QString>
#include <QStringList>
#include <algorithm>
#include <cstddef>
#include <expected>
#include <optional>
#include <ranges>
#include <utility>
#include <vector>

#include "mov/app/layer_words.hpp"
#include "mov/app/project_layer.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/to_list.hpp"
#include "mov/app/to_qstring.hpp"
#include "mov/core/datum.hpp"
#include "mov/core/meta.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/core/units.hpp"
#include "mov/view/layer_choices.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/series_display.hpp"
#include "mov/view/series_settings.hpp"

namespace mov::app {

namespace {

/// A field to state: "Not stated", then `choices` as `name` has them, at the
/// one that is `chosen`.
template <std::ranges::random_access_range R, class T, class Name>
[[nodiscard]] StatedField open_field(const R& choices,
                                     const std::optional<T>& chosen,
                                     Name name) {
  QStringList names{QStringLiteral("Not stated")};
  names += to_list(choices | std::views::transform(name));
  // Not found is as not stated.
  const auto found = std::ranges::find(choices, chosen);
  const auto place = std::ranges::distance(std::ranges::begin(choices), found);
  const int index =
      found != std::ranges::end(choices) ? static_cast<int>(place) + 1 : 0;
  return {.applies = true,
          .known = false,
          .text = names[index],
          .choices = names,
          .index = index};
}

[[nodiscard]] StatedField known_field(QString text) {
  return {.applies = true,
          .known = true,
          .text = std::move(text),
          .choices = {},
          .index = 0};
}

/// The element of `choices` that row `row` of a field states; nullopt for "Not
/// stated".
template <std::ranges::random_access_range R>
[[nodiscard]] std::optional<std::ranges::range_value_t<R>> choice_at(
    const R& choices, int row) {
  return row >= 1 and std::cmp_less_equal(row, std::ranges::size(choices))
             ? std::optional{choices[static_cast<std::size_t>(row) - 1]}
             : std::nullopt;
}

[[nodiscard]] QString quantity_name(core::Quantity quantity) {
  return to_qstring(core::info(quantity).long_name);
}
[[nodiscard]] QString unit_name(const core::Unit& unit) {
  return to_qstring(core::symbol(unit));
}
[[nodiscard]] QString datum_name(core::VerticalDatum datum) {
  return to_qstring(core::to_string(datum));
}

/// Whether the file calls the series only `value`.
[[nodiscard]] bool unnamed(const core::SeriesMeta& meta) {
  return meta.quantity() == core::QuantityId{core::GenericQuantity::value()};
}

/// Whether a fault is of the shift the layer has already, not of a statement.
[[nodiscard]] bool of_the_shift(view::SettingsFault fault) {
  return fault == view::SettingsFault::not_a_height or
         fault == view::SettingsFault::is_a_height or
         fault == view::SettingsFault::no_datum_to_leave or
         fault == view::SettingsFault::not_finite;
}

}  // namespace

UnitsForm::UnitsForm(ProjectLayerListModel& layers, QObject* parent)
    : QObject{parent}, layers_{layers} {
  QObject::connect(&layers_, &ProjectLayerListModel::removed, this,
                   [this](view::LayerId id) {
                     if (layer_ == id) {
                       close();
                     }
                   });
}

UnitsForm::~UnitsForm() = default;

const ProjectLayer* UnitsForm::layer() const {
  return layer_ ? layers_.find(*layer_) : nullptr;
}

const StationLayer* UnitsForm::stations() const {
  const ProjectLayer* const edited = layer();
  return edited != nullptr ? stations_of(*edited) : nullptr;
}

view::ColumnStatement* UnitsForm::stated() {
  return column_ < stated_.size() ? &stated_[column_] : nullptr;
}

const view::ColumnStatement* UnitsForm::stated() const {
  return column_ < stated_.size() ? &stated_[column_] : nullptr;
}

const core::SeriesMeta* UnitsForm::file() const {
  const StationLayer* const edited = stations();
  return edited != nullptr and column_ < stated_.size()
             ? &edited->data->table->schema()[column_]
             : nullptr;
}

core::QuantityId UnitsForm::quantity_now() const {
  const core::SeriesMeta meta =
      view::stated_meta(*file(), {.quantity = stated()->quantity});
  return meta.quantity();
}

std::vector<core::Unit> UnitsForm::units() const {
  return file() != nullptr ? view::unit_choices(quantity_now())
                           : std::vector<core::Unit>{};
}

void UnitsForm::open(int row) {
  const auto layers = layers_.layers();
  if (row < 0 or static_cast<std::size_t>(row) >= layers.size()) {
    return;
  }
  const ProjectLayer& edited = layers[static_cast<std::size_t>(row)];
  const StationLayer* const stations = stations_of(edited);
  if (stations == nullptr) {
    return;
  }
  layer_ = edited.id;
  column_ = 0;
  stated_ =
      core::to_vector(stations->set.series.columns() |
                      std::views::transform(&view::ColumnSettings::stated));
  Q_EMIT changed();
}

void UnitsForm::close() {
  layer_.reset();
  stated_.clear();
  column_ = 0;
  Q_EMIT changed();
}

bool UnitsForm::apply() {
  Entered settings = entered();
  if (not layer_ or not settings) {
    return false;
  }
  layers_.set_series(*layer_, *std::move(settings));
  return true;
}

void UnitsForm::setColumn(int column) {
  const auto k = static_cast<std::size_t>(column);
  if (column < 0 or k >= stated_.size() or k == column_) {
    return;
  }
  column_ = k;
  Q_EMIT changed();
}

void UnitsForm::chooseQuantity(int row) {
  view::ColumnStatement* const edited = stated();
  if (edited == nullptr or not unnamed(*file())) {
    return;
  }
  edited->quantity = choice_at(view::quantity_choices(), row);
  if (edited->unit and not std::ranges::contains(units(), *edited->unit)) {
    edited->unit.reset();
  }
  if (not core::datum_applicable(quantity_now())) {
    edited->datum.reset();
  }
  Q_EMIT changed();
}

void UnitsForm::chooseUnit(int row) {
  view::ColumnStatement* const edited = stated();
  if (edited == nullptr or file()->unit()) {
    return;
  }
  edited->unit = choice_at(units(), row);
  Q_EMIT changed();
}

void UnitsForm::chooseDatum(int row) {
  view::ColumnStatement* const edited = stated();
  if (edited == nullptr or file()->datum() or
      not core::datum_applicable(quantity_now())) {
    return;
  }
  edited->datum = choice_at(view::datum_choices, row);
  Q_EMIT changed();
}

// ---- What it shows ----

QString UnitsForm::layerName() const {
  const ProjectLayer* const edited = layer();
  return edited != nullptr ? edited->name : QString{};
}

QStringList UnitsForm::columnNames() const {
  const StationLayer* const edited = stations();
  if (edited == nullptr) {
    return {};
  }
  return to_list(edited->data->table->schema() |
                 std::views::transform([](const core::SeriesMeta& meta) {
                   return to_qstring(view::quantity_title(meta));
                 }));
}

StatedField UnitsForm::quantity() const {
  const core::SeriesMeta* const meta = file();
  if (meta == nullptr) {
    return {};
  }
  return unnamed(*meta) ? open_field(view::quantity_choices(),
                                     stated()->quantity, quantity_name)
                        : known_field(to_qstring(view::quantity_title(*meta)));
}

StatedField UnitsForm::unit() const {
  const core::SeriesMeta* const meta = file();
  if (meta == nullptr) {
    return {};
  }
  return meta->unit() ? known_field(unit_name(*meta->unit()))
                      : open_field(units(), stated()->unit, unit_name);
}

StatedField UnitsForm::datum() const {
  const core::SeriesMeta* const meta = file();
  if (meta == nullptr) {
    return {};
  }
  if (const auto known = meta->datum()) {
    return known_field(datum_name(*known));
  }
  return core::datum_applicable(quantity_now())
             ? open_field(view::datum_choices, stated()->datum, datum_name)
             : StatedField{};
}

bool UnitsForm::complete() const {
  const StationLayer* const edited = stations();
  return edited != nullptr and
         std::ranges::all_of(
             edited->data->table->schema(), [](const core::SeriesMeta& meta) {
               return not unnamed(meta) and meta.unit() and
                      (meta.datum() or
                       not core::datum_applicable(meta.quantity()));
             });
}

UnitsForm::Entered UnitsForm::entered() const {
  const StationLayer* const edited = stations();
  if (edited == nullptr) {
    return std::unexpected{QString{}};
  }
  view::SeriesSettings::Fields fields = edited->set.series.fields();
  // A loop: columns and statements side by side.
  for (std::size_t k = 0; k < fields.columns.size(); ++k) {
    fields.columns[k].stated = stated_[k];
  }
  return view::SeriesSettings::make(edited->data->table->schema(),
                                    std::move(fields))
      .transform_error([&](const view::SettingsError& error) {
        const QString words =
            of_the_shift(error.fault)
                ? QStringLiteral(
                      "This series is shifted, and the shift does not go with "
                      "this. Remove the shift first.")
                : layer_words::fault(error.fault);
        const bool here = not error.column or error.column->value() == column_;
        return here ? words
                    : QStringLiteral("%1: %2").arg(
                          columnNames()[static_cast<qsizetype>(
                              error.column->value())],
                          words);
      });
}

QString UnitsForm::problem() const {
  const Entered settings = entered();
  return settings ? QString{} : settings.error();
}

}  // namespace mov::app

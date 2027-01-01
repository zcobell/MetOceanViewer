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

#include "mov/app/edited_series.hpp"
#include "mov/app/layer_key.hpp"
#include "mov/app/layer_words.hpp"
#include "mov/app/project_layer.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/to_list.hpp"
#include "mov/app/to_qstring.hpp"
#include "mov/core/datum.hpp"
#include "mov/core/meta.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/series_settings.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/core/units.hpp"
#include "mov/view/layer_choices.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/series_display.hpp"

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

}  // namespace

UnitsForm::UnitsForm(ProjectLayerListModel& layers, QObject* parent)
    : QObject{parent}, layers_{layers}, edited_{layers} {
  QObject::connect(&layers_, &ProjectLayerListModel::removed, this,
                   [this](view::LayerId id) {
                     if (edited_.id() == id) {
                       close();
                     }
                   });
  QObject::connect(&layers_, &ProjectLayerListModel::replaced, this,
                   [this] { close(); });
}

UnitsForm::~UnitsForm() = default;

core::ColumnStatement* UnitsForm::stated() {
  return edited_.column() < stated_.size() ? &stated_[edited_.column()]
                                           : nullptr;
}

const core::ColumnStatement* UnitsForm::stated() const {
  return edited_.column() < stated_.size() ? &stated_[edited_.column()]
                                           : nullptr;
}

core::ColumnFields UnitsForm::fields() const {
  return core::fields_of(*file(), *stated());
}

std::vector<core::Unit> UnitsForm::units() const {
  std::vector<core::Unit> units =
      view::unit_choices(core::quantity_with(*file(), *stated()));
  if (file()->datum()) {
    // Nothing but a height is above a datum.
    std::erase_if(units, [](const core::Unit& unit) {
      return not std::holds_alternative<core::LengthUnit>(unit);
    });
  }
  return units;
}

void UnitsForm::open(const LayerKey& layer) {
  if (not edited_.open(layer)) {
    return;
  }
  stated_ =
      core::to_vector(stations()->set().series.columns() |
                      std::views::transform(&core::ColumnSettings::stated));
  Q_EMIT changed();
}

void UnitsForm::close() {
  edited_.close();
  stated_.clear();
  Q_EMIT changed();
}

bool UnitsForm::apply() {
  const std::optional<view::LayerId> layer = edited_.id();
  Entered settings = entered();
  return layer and settings and
         layers_.set_series(*layer, std::move(*settings).fields()).has_value();
}

void UnitsForm::setColumn(int column) {
  if (edited_.choose(column)) {
    Q_EMIT changed();
  }
}

void UnitsForm::state(const core::ColumnStatement& next) {
  *stated() = core::without_misfits(*file(), next);
  Q_EMIT changed();
}

void UnitsForm::chooseQuantity(int row) {
  if (file() == nullptr or fields().quantity != core::FileSays::open) {
    return;
  }
  core::ColumnStatement next = *stated();
  next.quantity = choice_at(view::quantity_choices(), row);
  state(next);
}

void UnitsForm::chooseUnit(int row) {
  if (file() == nullptr or fields().unit != core::FileSays::open) {
    return;
  }
  core::ColumnStatement next = *stated();
  next.unit = choice_at(units(), row);
  state(next);
}

void UnitsForm::chooseDatum(int row) {
  if (file() == nullptr or fields().datum != core::FileSays::open) {
    return;
  }
  core::ColumnStatement next = *stated();
  next.datum = choice_at(view::datum_choices, row);
  state(next);
}

// ---- What it shows ----

QString UnitsForm::layerName() const { return edited_.layer_name(); }

QStringList UnitsForm::columnNames() const { return edited_.names(); }

StatedField UnitsForm::quantity() const {
  if (file() == nullptr) {
    return {};
  }
  return fields().quantity == core::FileSays::open
             ? open_field(view::quantity_choices(), stated()->quantity,
                          quantity_name)
             : known_field(to_qstring(view::quantity_title(*file())));
}

StatedField UnitsForm::unit() const {
  if (file() == nullptr) {
    return {};
  }
  return file()->unit() ? known_field(unit_name(*file()->unit()))
                        : open_field(units(), stated()->unit, unit_name);
}

StatedField UnitsForm::datum() const {
  if (file() == nullptr) {
    return {};
  }
  if (const auto known = file()->datum()) {
    return known_field(datum_name(*known));
  }
  return fields().datum == core::FileSays::open
             ? open_field(view::datum_choices, stated()->datum, datum_name)
             : StatedField{};
}

bool UnitsForm::complete() const {
  if (file() == nullptr) {
    return false;
  }
  using enum core::FileSays;
  // Of the file alone: a statement can be taken back.
  const core::ColumnFields says = core::fields_of(*file(), {});
  return says.quantity != open and says.unit != open and says.datum != open;
}

bool UnitsForm::edited() const {
  const StationLayer* const of = stations();
  return of != nullptr and
         not std::ranges::equal(stated_, of->set().series.columns(), {}, {},
                                &core::ColumnSettings::stated);
}

UnitsForm::Entered UnitsForm::entered() const {
  const StationLayer* const edited = stations();
  if (edited == nullptr) {
    return std::unexpected{QString{}};
  }
  core::SeriesSettings::Fields fields = edited->set().series.fields();
  // A loop: columns and statements side by side.
  for (std::size_t k = 0; k < fields.columns.size(); ++k) {
    fields.columns[k].stated = stated_[k];
  }
  return core::SeriesSettings::make(edited->data()->table->schema(),
                                    std::move(fields))
      .transform_error([&](const core::SettingsError& error) {
        const QString words =
            core::is_of_shift(error.fault)
                ? QStringLiteral(
                      "This series is shifted, and the shift does not go with "
                      "this. Remove the shift first.")
                : layer_words::fault(error.fault);
        return edited_.named(error, words);
      });
}

QString UnitsForm::problem() const {
  const Entered settings = entered();
  return settings ? QString{} : settings.error();
}

}  // namespace mov::app

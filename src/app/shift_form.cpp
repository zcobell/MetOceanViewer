// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/shift_form.hpp"

#include <QLatin1Char>
#include <QLocale>
#include <QObject>
#include <QString>
#include <QStringList>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <expected>
#include <optional>
#include <ranges>
#include <utility>
#include <variant>
#include <vector>

#include "mov/app/display_setting.hpp"
#include "mov/app/layer_words.hpp"
#include "mov/app/project_layer.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/to_list.hpp"
#include "mov/app/to_qstring.hpp"
#include "mov/core/datum.hpp"
#include "mov/core/meta.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/time.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/core/units.hpp"
#include "mov/view/layer_choices.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/project_summary.hpp"
#include "mov/view/series_display.hpp"
#include "mov/view/series_settings.hpp"
#include "mov/view/station_settings.hpp"

namespace mov::app {

namespace {

constexpr double ms_per_hour = 3'600'000.0;

/// The number the user typed, in their locale or with a decimal point; 0 for
/// nothing. nullopt for what is no number.
[[nodiscard]] std::optional<double> number_in(QString text) {
  text = text.trimmed();
  text.replace(QChar{0x2212}, QLatin1Char{'-'});  // the minus sign
  if (text.isEmpty()) {
    return 0.0;
  }
  // A loop over two locales. Without group separators: "1.234" is not 1234
  // where the decimal sign is a comma.
  for (QLocale locale : {QLocale{}, QLocale::c()}) {
    locale.setNumberOptions(QLocale::RejectGroupSeparator);
    bool ok = false;
    const double value = locale.toDouble(text, &ok);
    if (ok and std::isfinite(value)) {
      return value;
    }
  }
  return std::nullopt;
}

/// The amount a shift adds, in `unit` for a height and as it is otherwise.
[[nodiscard]] double amount_of(const view::ColumnShift& shift,
                               core::LengthUnit unit) {
  return std::visit(
      core::Overloaded{
          [unit](const view::Raise& raise) { return raise.by.as(unit); },
          [unit](const view::Rebase& rebase) { return rebase.by.as(unit); },
          [](const view::PlainOffset& offset) { return offset.by; }},
      shift);
}

/// A field's text of an amount: "+0.12"; empty for none.
[[nodiscard]] QString amount_text(double amount) {
  return amount == 0.0
             ? QString{}
             : layer_words::signed_amount(QLocale{}, amount, std::nullopt);
}

/// `value` of a series of `meta` in the unit it is entered in: a height in
/// `length`, anything else in its own.
[[nodiscard]] double entered_as(double value, const core::SeriesMeta& meta,
                                core::LengthUnit length) {
  const auto* const unit =
      meta.unit() ? std::get_if<core::LengthUnit>(&*meta.unit()) : nullptr;
  return view::is_height(meta) and unit != nullptr
             ? core::Length::in(value, *unit).as(length)
             : value;
}

}  // namespace

ShiftForm::ShiftForm(ProjectLayerListModel& layers,
                     const DisplaySetting& display, QObject* parent)
    : QObject{parent}, layers_{layers}, display_{display} {
  QObject::connect(&layers_, &ProjectLayerListModel::removed, this,
                   [this](view::LayerId id) {
                     if (layer_ == id) {
                       close();
                     }
                   });
}

ShiftForm::~ShiftForm() = default;

// ---- The layer ----

const ProjectLayer* ShiftForm::layer() const {
  return layer_ ? layers_.find(*layer_) : nullptr;
}

const StationLayer* ShiftForm::stations() const {
  const ProjectLayer* const edited = layer();
  return edited != nullptr ? stations_of(*edited) : nullptr;
}

ShiftForm::Draft* ShiftForm::draft() {
  return column_ < drafts_.size() ? &drafts_[column_] : nullptr;
}

const ShiftForm::Draft* ShiftForm::draft() const {
  return column_ < drafts_.size() ? &drafts_[column_] : nullptr;
}

core::SeriesMeta ShiftForm::meta_of(const StationLayer& stations,
                                    std::size_t column) {
  return view::stated_meta(
      stations.data->table->schema()[column],
      stations.set.series.column(core::ColumnIndex{column}).stated);
}

ShiftForm::Draft ShiftForm::draft_of(const StationLayer& stations,
                                     std::size_t column) const {
  const std::optional<view::ColumnShift>& shift =
      stations.set.series.column(core::ColumnIndex{column}).shift;
  const auto* const rebase =
      shift ? std::get_if<view::Rebase>(&*shift) : nullptr;
  return Draft{
      .amount =
          shift ? amount_text(amount_of(*shift, core::units_of(units_).length))
                : QString{},
      .another = rebase != nullptr,
      .onto = rebase != nullptr ? std::optional{rebase->onto} : std::nullopt};
}

QString ShiftForm::hours_of(const StationLayer& stations) {
  return amount_text(static_cast<double>(stations.set.series.later().count()) /
                     ms_per_hour);
}

void ShiftForm::open(int row) {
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
  units_ = display_.units();
  column_ = 0;
  drafts_ = core::to_vector(
      std::views::iota(std::size_t{0}, stations->data->table->schema().size()) |
      std::views::transform(
          [&](std::size_t k) { return draft_of(*stations, k); }));
  hours_ = hours_of(*stations);
  Q_EMIT changed();
}

void ShiftForm::close() {
  layer_.reset();
  drafts_.clear();
  hours_.clear();
  column_ = 0;
  Q_EMIT changed();
}

bool ShiftForm::apply() {
  Entered settings = entered();
  if (not layer_ or not settings) {
    return false;
  }
  layers_.set_series(*layer_, *std::move(settings));
  return true;
}

void ShiftForm::removeShift() {
  const StationLayer* const edited = stations();
  if (edited == nullptr or not layer_) {
    return;
  }
  view::SeriesSettings::Fields fields = edited->set.series.fields();
  fields.later = {};
  std::ranges::for_each(fields.columns, [](view::ColumnSettings& column) {
    column.shift.reset();
  });
  // Without a shift nothing of it can be wrong.
  if (auto settings = view::SeriesSettings::make(edited->data->table->schema(),
                                                 std::move(fields))) {
    layers_.set_series(*layer_, *std::move(settings));
  }
}

// ---- The entries ----

QString ShiftForm::layerName() const {
  const ProjectLayer* const edited = layer();
  return edited != nullptr ? edited->name : QString{};
}

QStringList ShiftForm::columnNames() const {
  const StationLayer* const edited = stations();
  if (edited == nullptr) {
    return {};
  }
  return to_list(std::views::iota(std::size_t{0}, drafts_.size()) |
                 std::views::transform([&](std::size_t k) {
                   return to_qstring(view::quantity_title(meta_of(*edited, k)));
                 }));
}

void ShiftForm::setColumn(int column) {
  const auto k = static_cast<std::size_t>(column);
  if (column < 0 or k >= drafts_.size() or k == column_) {
    return;
  }
  column_ = k;
  Q_EMIT changed();
}

QString ShiftForm::columnLine() const {
  const StationLayer* const edited = stations();
  if (edited == nullptr or draft() == nullptr) {
    return {};
  }
  const core::SeriesMeta meta = meta_of(*edited, column_);
  QStringList parts{to_qstring(view::quantity_title(meta)),
                    to_qstring(view::unit_line(meta))};
  parts.removeAll(QString{});
  return parts.join(QStringLiteral(", "));
}

bool ShiftForm::isHeight() const {
  const StationLayer* const edited = stations();
  return edited != nullptr and draft() != nullptr and
         view::is_height(meta_of(*edited, column_));
}

QString ShiftForm::amount() const {
  return draft() != nullptr ? draft()->amount : QString{};
}

void ShiftForm::setAmount(const QString& text) {
  if (Draft* const edited = draft();
      edited != nullptr and edited->amount != text) {
    edited->amount = text;
    Q_EMIT changed();
  }
}

QString ShiftForm::amountUnit() const {
  const StationLayer* const edited = stations();
  if (edited == nullptr or draft() == nullptr) {
    return {};
  }
  const core::SeriesMeta meta = meta_of(*edited, column_);
  if (view::is_height(meta)) {
    return to_qstring(core::symbol(core::units_of(units_).length));
  }
  return meta.unit() ? to_qstring(core::symbol(*meta.unit())) : QString{};
}

void ShiftForm::setHours(const QString& text) {
  if (hours_ != text) {
    hours_ = text;
    Q_EMIT changed();
  }
}

QString ShiftForm::datumNow() const {
  const StationLayer* const edited = stations();
  if (edited == nullptr or draft() == nullptr) {
    return {};
  }
  const auto datum = meta_of(*edited, column_).datum();
  return datum ? to_qstring(core::to_string(*datum)) : QString{};
}

bool ShiftForm::onAnotherDatum() const {
  return draft() != nullptr and draft()->another;
}

void ShiftForm::setOnAnotherDatum(bool another) {
  if (Draft* const edited = draft();
      edited != nullptr and edited->another != another) {
    edited->another = another;
    Q_EMIT changed();
  }
}

std::vector<core::VerticalDatum> ShiftForm::datums() const {
  const StationLayer* const edited = stations();
  if (edited == nullptr or draft() == nullptr) {
    return {};
  }
  const auto now = meta_of(*edited, column_).datum();
  return core::to_vector(
      view::datum_choices |
      std::views::filter([now](core::VerticalDatum d) { return now != d; }));
}

QStringList ShiftForm::datumNames() const {
  return to_list(datums() | std::views::transform([](core::VerticalDatum d) {
                   return to_qstring(core::to_string(d));
                 }));
}

int ShiftForm::datumIndex() const {
  if (draft() == nullptr or not draft()->onto) {
    return -1;
  }
  const std::vector<core::VerticalDatum> all = datums();
  const auto found = std::ranges::find(all, *draft()->onto);
  return found != all.end() ? static_cast<int>(found - all.begin()) : -1;
}

void ShiftForm::setDatumIndex(int index) {
  const std::vector<core::VerticalDatum> all = datums();
  Draft* const edited = draft();
  if (edited == nullptr or index < 0 or
      static_cast<std::size_t>(index) >= all.size()) {
    return;
  }
  const core::VerticalDatum chosen = all[static_cast<std::size_t>(index)];
  if (edited->onto != chosen) {
    edited->onto = chosen;
    Q_EMIT changed();
  }
}

// ---- What they come to ----

std::expected<std::optional<view::ColumnShift>, QString> ShiftForm::shift_of(
    const StationLayer& stations, std::size_t column) const {
  const Draft& typed = drafts_[column];
  const std::optional<view::ColumnShift>& has =
      stations.set.series.column(core::ColumnIndex{column}).shift;
  const core::LengthUnit unit = core::units_of(units_).length;
  // Text that was not edited stands for the amount it was made from, of which
  // it shows three decimals.
  const bool untouched =
      has and typed.amount == draft_of(stations, column).amount;
  const std::optional<double> amount =
      untouched ? std::optional{amount_of(*has, unit)}
                : number_in(typed.amount);
  if (not amount) {
    return std::unexpected{
        QStringLiteral("Enter a number, such as 0.12 or -0.12.")};
  }
  if (not view::is_height(meta_of(stations, column))) {
    return *amount == 0.0
               ? std::optional<view::ColumnShift>{}
               : std::optional<view::ColumnShift>{view::PlainOffset{*amount}};
  }
  const core::Length by = core::Length::in(*amount, unit);
  if (typed.another) {
    if (not typed.onto) {
      return std::unexpected{
          QStringLiteral("Choose the datum the heights are then on.")};
    }
    return view::Rebase{.by = by, .onto = *typed.onto};
  }
  return *amount == 0.0 ? std::optional<view::ColumnShift>{}
                        : std::optional<view::ColumnShift>{view::Raise{by}};
}

std::expected<std::chrono::milliseconds, QString> ShiftForm::later_of(
    const StationLayer& stations) const {
  if (hours_ == hours_of(stations)) {
    return stations.set.series.later();
  }
  const std::optional<double> hours = number_in(hours_);
  if (not hours) {
    return std::unexpected{
        QStringLiteral("Enter the hours as a number, such as 1 or -0.5.")};
  }
  const double ms = *hours * ms_per_hour;
  // Beyond it make refuses; the conversion below needs it.
  constexpr auto most = static_cast<double>(core::max_abs_time_ms);
  if (std::abs(ms) > most) {
    return std::unexpected{
        layer_words::fault(view::SettingsFault::time_out_of_range)};
  }
  return std::chrono::milliseconds{std::llround(ms)};
}

ShiftForm::Entered ShiftForm::entered() const {
  const StationLayer* const edited = stations();
  if (edited == nullptr) {
    return std::unexpected{QString{}};
  }
  // Of several columns, whose fault it is.
  const auto named = [&](std::size_t k, const QString& words) {
    return k == column_ ? words
                        : QStringLiteral("%1: %2").arg(
                              columnNames()[static_cast<qsizetype>(k)], words);
  };
  view::SeriesSettings::Fields fields = edited->set.series.fields();
  // A loop: it ends at the first entry at fault.
  for (std::size_t k = 0; k < fields.columns.size(); ++k) {
    auto shift = shift_of(*edited, k);
    if (not shift) {
      return std::unexpected{named(k, shift.error())};
    }
    fields.columns[k].shift = *std::move(shift);
  }
  const auto later = later_of(*edited);
  if (not later) {
    return std::unexpected{later.error()};
  }
  fields.later = *later;
  return view::SeriesSettings::make(edited->data->table->schema(),
                                    std::move(fields))
      .transform_error([&](const view::SettingsError& error) {
        const QString words = layer_words::fault(error.fault);
        return error.column ? named(error.column->value(), words) : words;
      });
}

QString ShiftForm::problem() const {
  const Entered settings = entered();
  return settings ? QString{} : settings.error();
}

QString ShiftForm::example() const {
  const StationLayer* const of = stations();
  const Entered settings = entered();
  if (of == nullptr or not settings or draft() == nullptr) {
    return {};
  }
  const std::optional<view::ColumnExtremes>& extremes =
      of->data->extremes[column_];
  if (not extremes) {
    return {};
  }
  const core::SeriesMeta& meta = of->data->table->schema()[column_];
  const view::ColumnSettings& now =
      settings->column(core::ColumnIndex{column_});
  view::ColumnSettings unshifted = now;
  unshifted.shift.reset();
  // A negative scale makes the lowest the highest.
  const view::ValueAt& highest =
      now.scale.scale() < 0.0 ? extremes->lowest : extremes->highest;
  const QLocale locale;
  const auto told = [&](const view::ColumnSettings& with) {
    const core::SeriesMeta is = view::adjusted_meta(meta, with);
    const QString text = layer_words::amount(
        locale, entered_as(view::adjusted_value(highest.value, meta, with), is,
                           core::units_of(units_).length));
    const QString unit = amountUnit();
    // Its datum, if that changes.
    const bool of_datum = draft()->another and isHeight() and is.datum();
    return text + (unit.isEmpty() ? unit : QStringLiteral(" ") + unit) +
           (of_datum ? QStringLiteral(" above ") +
                           to_qstring(core::to_string(*is.datum()))
                     : QString{});
  };
  const core::FileStation& at = of->data->table->station(highest.station);
  QString sentence =
      QStringLiteral("At %1, the %2 highest value goes from %3 to %4.")
          .arg(to_qstring(at.name.empty() ? at.id.view() : at.name.view()),
               of->set.role == view::LayerRole::model
                   ? QStringLiteral("run's")
                   : QStringLiteral("layer's"),
               told(unshifted), told(now));
  if (const QString later = layer_words::later(locale, settings->later());
      not later.isEmpty()) {
    sentence += QStringLiteral(" Every value is %1.").arg(later);
  }
  return sentence;
}

bool ShiftForm::shifted() const {
  const StationLayer* const edited = stations();
  return edited != nullptr and
         (edited->set.series.later() != std::chrono::milliseconds{0} or
          std::ranges::any_of(edited->set.series.columns(),
                              [](const view::ColumnSettings& column) {
                                return column.shift.has_value();
                              }));
}

}  // namespace mov::app

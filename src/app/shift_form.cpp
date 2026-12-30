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
#include "mov/app/edited_series.hpp"
#include "mov/app/layer_key.hpp"
#include "mov/app/layer_words.hpp"
#include "mov/app/project_layer.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/to_list.hpp"
#include "mov/app/to_qstring.hpp"
#include "mov/app/typed_number.hpp"
#include "mov/core/datum.hpp"
#include "mov/core/meta.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/series_settings.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/time.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/core/units.hpp"
#include "mov/view/layer_choices.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/project_summary.hpp"
#include "mov/view/series_display.hpp"
#include "mov/view/shift_example.hpp"
#include "mov/view/station_settings.hpp"
#include "mov/view/time_amount.hpp"

namespace mov::app {

namespace {

/// The amount a shift adds, in `unit` for a height and as it is otherwise.
[[nodiscard]] double amount_of(const core::ColumnShift& shift,
                               core::LengthUnit unit) {
  return std::visit(
      core::Overloaded{
          [unit](const core::Raise& raise) { return raise.by.as(unit); },
          [unit](const core::Rebase& rebase) { return rebase.by.as(unit); },
          [](const core::PlainOffset& offset) { return offset.by; }},
      shift);
}

/// The amount of a height's shift, exactly; nullopt for any other.
[[nodiscard]] std::optional<core::Length> length_of(
    const core::ColumnShift& shift) {
  return std::visit(core::Overloaded{[](const core::PlainOffset&) {
                                       return std::optional<core::Length>{};
                                     },
                                     [](const auto& height) {
                                       return std::optional{height.by};
                                     }},
                    shift);
}

/// The number in one of the form's fields: 0 for a blank one, which shifts by
/// nothing. nullopt for what is no number.
[[nodiscard]] std::optional<double> number_or_none(const QString& text) {
  return text.trimmed().isEmpty() ? 0.0 : typed_number(text);
}

/// A field's text of an amount: "+0.12", "0". Without group separators, which
/// typed_number does not take.
[[nodiscard]] QString amount_text(double amount) {
  QLocale locale;
  locale.setNumberOptions(QLocale::OmitGroupSeparator);
  return amount == 0.0
             ? QStringLiteral("0")
             : layer_words::signed_amount(locale, amount, std::nullopt);
}

}  // namespace

ShiftForm::ShiftForm(ProjectLayerListModel& layers,
                     const DisplaySetting& display, QObject* parent)
    : QObject{parent}, layers_{layers}, display_{display}, edited_{layers} {
  QObject::connect(&layers_, &ProjectLayerListModel::removed, this,
                   [this](view::LayerId id) {
                     if (edited_.id() == id) {
                       close();
                     }
                   });
}

ShiftForm::~ShiftForm() = default;

// ---- The layer ----

ShiftForm::Draft* ShiftForm::draft() {
  return edited_.column() < drafts_.size() ? &drafts_[edited_.column()]
                                           : nullptr;
}

const ShiftForm::Draft* ShiftForm::draft() const {
  return edited_.column() < drafts_.size() ? &drafts_[edited_.column()]
                                           : nullptr;
}

core::SeriesMeta ShiftForm::meta_of(const StationLayer& stations,
                                    std::size_t column) {
  return core::stated_meta(
      stations.data()->table->schema()[column],
      stations.set().series.column(core::ColumnIndex{column}).stated);
}

ShiftForm::Draft ShiftForm::draft_of(const StationLayer& stations,
                                     std::size_t column) const {
  const core::ColumnSettings& has =
      stations.set().series.column(core::ColumnIndex{column});
  const std::optional<core::ColumnShift>& shift = has.shift;
  const auto* const rebase =
      shift ? std::get_if<core::Rebase>(&*shift) : nullptr;
  return Draft{
      .scale = has.scale,
      .amount =
          shift ? amount_text(amount_of(*shift, core::units_of(units_).length))
                : QString{},
      .another = rebase != nullptr,
      .onto = rebase != nullptr ? std::optional{rebase->onto} : std::nullopt};
}

ShiftForm::LaterDraft ShiftForm::later_draft_of(const StationLayer& stations) {
  const auto later = stations.set().series.later();
  if (later == std::chrono::milliseconds{0}) {
    return {};
  }
  const view::TimeAmount told = view::amount_of(later);
  return {.amount = amount_text(told.count), .unit = told.unit};
}

void ShiftForm::open(const LayerKey& layer) {
  if (not edited_.open(layer)) {
    return;
  }
  const StationLayer& stations = *edited_.stations();
  units_ = display_.units();
  drafts_ = core::to_vector(
      std::views::iota(std::size_t{0}, stations.set().series.columns().size()) |
      std::views::transform(
          [&](std::size_t k) { return draft_of(stations, k); }));
  later_ = later_draft_of(stations);
  Q_EMIT changed();
}

void ShiftForm::close() {
  edited_.close();
  drafts_.clear();
  later_ = {};
  Q_EMIT changed();
}

bool ShiftForm::apply() {
  const std::optional<view::LayerId> layer = edited_.id();
  Entered settings = entered();
  return layer and settings and
         layers_.set_series(*layer, std::move(*settings).fields()).has_value();
}

void ShiftForm::removeFactor() {
  if (Draft* const edited = draft(); edited != nullptr and edited->scale) {
    edited->scale.reset();
    Q_EMIT changed();
  }
}

void ShiftForm::removeShift() {
  const StationLayer* const edited = stations();
  if (edited == nullptr) {
    return;
  }
  core::SeriesSettings::Fields fields = edited->set().series.fields();
  fields.later = {};
  std::ranges::for_each(fields.columns, [](core::ColumnSettings& column) {
    column.shift.reset();
  });
  // Without a shift nothing of it can be wrong.
  layers_.set_series(edited->id(), std::move(fields)).value();
}

// ---- The entries ----

QString ShiftForm::layerName() const { return edited_.layer_name(); }

QStringList ShiftForm::columnNames() const { return edited_.names(); }

void ShiftForm::setColumn(int column) {
  if (edited_.choose(column)) {
    Q_EMIT changed();
  }
}

QString ShiftForm::columnLine() const {
  const StationLayer* const edited = stations();
  if (edited == nullptr or draft() == nullptr) {
    return {};
  }
  const core::SeriesMeta meta = meta_of(*edited, edited_.column());
  QStringList parts{to_qstring(view::quantity_title(meta)),
                    to_qstring(view::unit_line(meta))};
  parts.removeAll(QString{});
  return parts.join(QStringLiteral(", "));
}

QString ShiftForm::factor() const {
  return draft() != nullptr
             ? layer_words::factor(QLocale{}, {.scale = draft()->scale})
             : QString{};
}

bool ShiftForm::isHeight() const {
  const StationLayer* const edited = stations();
  return edited != nullptr and draft() != nullptr and
         core::is_height(meta_of(*edited, edited_.column()));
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
  const core::SeriesMeta meta = meta_of(*edited, edited_.column());
  if (core::is_height(meta)) {
    return to_qstring(core::symbol(core::units_of(units_).length));
  }
  return meta.unit() ? to_qstring(core::symbol(*meta.unit())) : QString{};
}

void ShiftForm::setLater(const QString& text) {
  if (later_.amount != text) {
    later_.amount = text;
    Q_EMIT changed();
  }
}

void ShiftForm::setLaterUnit(int index) {
  if (index < 0 or
      static_cast<std::size_t>(index) >= view::time_unit_table.size()) {
    return;
  }
  const view::TimeUnit chosen =
      view::time_unit_table[static_cast<std::size_t>(index)].unit;
  if (later_.unit != chosen) {
    later_.unit = chosen;
    Q_EMIT changed();
  }
}

QStringList ShiftForm::laterUnitNames() {
  return to_list(view::time_unit_table |
                 std::views::transform([](const view::TimeUnitInfo& unit) {
                   return to_qstring(unit.symbol);
                 }));
}

QString ShiftForm::datumNow() const {
  const StationLayer* const edited = stations();
  if (edited == nullptr or draft() == nullptr) {
    return {};
  }
  const auto datum = meta_of(*edited, edited_.column()).datum();
  return datum ? to_qstring(core::to_string(*datum)) : QString{};
}

QString ShiftForm::datumObstacle() const {
  if (not isHeight()) {
    return {};
  }
  const auto datum = meta_of(*stations(), edited_.column()).datum();
  if (not datum) {
    return layer_words::fault(core::SettingsFault::no_datum_to_leave);
  }
  return core::comparable_across_stations(*datum)
             ? QString{}
             : layer_words::fault(core::SettingsFault::leaves_station_datum);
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
  const auto now = meta_of(*edited, edited_.column()).datum();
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

std::expected<std::optional<core::ColumnShift>, QString> ShiftForm::shift_of(
    const StationLayer& stations, std::size_t column) const {
  const Draft& typed = drafts_[column];
  const core::SeriesMeta meta = meta_of(stations, column);
  const bool rebases = typed.another and core::is_height(meta);
  if (rebases and not typed.onto) {
    return std::unexpected{
        QStringLiteral("Choose the datum the heights are then on.")};
  }
  if (rebases and typed.amount.trimmed().isEmpty()) {
    // Heights would else be named otherwise and stay where they are.
    return std::unexpected{QStringLiteral(
        "Enter what is added to every height. Enter 0 if the two datums are at "
        "the same height.")};
  }
  const std::optional<core::ColumnShift>& has =
      stations.set().series.column(core::ColumnIndex{column}).shift;
  const core::LengthUnit unit = core::units_of(units_).length;
  // Text that was not edited stands for the amount it was made from, of which
  // it shows three decimals.
  const bool untouched =
      has and typed.amount == draft_of(stations, column).amount;
  const std::optional<double> amount =
      untouched ? std::optional{amount_of(*has, unit)}
                : number_or_none(typed.amount);
  if (not amount) {
    return std::unexpected{
        QStringLiteral("Enter a number, such as 0.12 or -0.12.")};
  }
  if (not core::is_height(meta)) {
    return core::PlainOffset{.by = *amount, .unit = meta.unit()};
  }
  const core::Length by = (untouched ? length_of(*has) : std::nullopt)
                              .value_or(core::Length::in(*amount, unit));
  if (not rebases) {
    return core::Raise{by};
  }
  if (not meta.datum()) {
    return std::unexpected{
        layer_words::fault(core::SettingsFault::no_datum_to_leave)};
  }
  return core::Rebase{.from = *meta.datum(), .by = by, .onto = *typed.onto};
}

std::expected<std::chrono::milliseconds, QString> ShiftForm::later_of(
    const StationLayer& stations) const {
  if (later_ == later_draft_of(stations)) {
    return stations.set().series.later();
  }
  const std::optional<double> amount = number_or_none(later_.amount);
  if (not amount) {
    return std::unexpected{
        QStringLiteral("Enter how much later as a number, such as 1 or -0.5.")};
  }
  const double ms =
      *amount * static_cast<double>(view::info(later_.unit).length.count());
  // Beyond it make refuses; the conversion below needs it.
  constexpr auto most = static_cast<double>(core::max_abs_time_ms);
  if (std::abs(ms) > most) {
    return std::unexpected{
        layer_words::fault(core::SettingsFault::time_out_of_range)};
  }
  return std::chrono::milliseconds{std::llround(ms)};
}

ShiftForm::Entered ShiftForm::entered() const {
  const StationLayer* const edited = stations();
  if (edited == nullptr) {
    return std::unexpected{QString{}};
  }
  core::SeriesSettings::Fields fields = edited->set().series.fields();
  // A loop: it ends at the first entry at fault.
  for (std::size_t k = 0; k < fields.columns.size(); ++k) {
    auto shift = shift_of(*edited, k);
    if (not shift) {
      return std::unexpected{edited_.named(k, shift.error())};
    }
    fields.columns[k].scale = drafts_[k].scale;
    fields.columns[k].shift = *std::move(shift);
  }
  const auto later = later_of(*edited);
  if (not later) {
    return std::unexpected{later.error()};
  }
  fields.later = *later;
  return core::SeriesSettings::make(edited->data()->table->schema(),
                                    std::move(fields))
      .transform_error([&](const core::SettingsError& error) {
        return edited_.named(error, layer_words::fault(error.fault));
      });
}

QString ShiftForm::problem() const {
  const Entered settings = entered();
  return settings ? QString{} : settings.error();
}

QString ShiftForm::example() const {
  const StationLayer* const of = stations();
  const Entered settings = entered();
  if (not settings or draft() == nullptr) {
    return {};
  }
  const std::size_t k = edited_.column();
  const core::StationTable& table = *of->data()->table;
  const auto value = of->data()->extremes[k].and_then(
      [&](const view::ColumnExtremes& extremes) {
        return view::shift_example(extremes, table.schema()[k],
                                   settings->column(core::ColumnIndex{k}),
                                   units_);
      });
  const QLocale locale;
  QStringList told;
  if (value) {
    told << layer_words::example(locale, *value, table.station(value->station),
                                 of->set().role);
  }
  if (const QString later = layer_words::later(locale, settings->later());
      not later.isEmpty()) {
    told << QStringLiteral("Every value is %1.").arg(later);
  }
  return told.join(QLatin1Char{' '});
}

bool ShiftForm::shifted() const {
  const StationLayer* const edited = stations();
  return edited != nullptr and
         (edited->set().series.later() != std::chrono::milliseconds{0} or
          std::ranges::any_of(edited->set().series.columns(),
                              [](const core::ColumnSettings& column) {
                                return column.shift.has_value();
                              }));
}

}  // namespace mov::app

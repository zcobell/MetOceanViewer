// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/query.hpp"

#include <QDate>
#include <QDateTime>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QTime>
#include <QTimeZone>
#include <QVariant>
#include <QtCore/QtLogging>
#include <QtCore/QtTypes>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <string_view>
#include <utility>
#include <variant>

#include "mov/app/choice_catalog.hpp"
#include "mov/app/clock.hpp"
#include "mov/app/display_setting.hpp"
#include "mov/app/menu_list_model.hpp"
#include "mov/app/selection.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/station.hpp"
#include "mov/core/time.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/view/civil_time.hpp"
#include "mov/view/edit_effect.hpp"
#include "mov/view/history_limit.hpp"
#include "mov/view/menu_rows.hpp"
#include "mov/view/network_table.hpp"
#include "mov/view/query_state.hpp"
#include "mov/view/range_preset.hpp"

namespace mov::app {

namespace {

[[nodiscard]] QString text_of(std::string_view s) {
  return QString::fromUtf8(s.data(), static_cast<qsizetype>(s.size()));
}

/// A QML index as a row; nullopt for a negative one.
[[nodiscard]] std::optional<std::size_t> row_from_qml_index(int index) {
  if (index < 0) {
    return std::nullopt;
  }
  return static_cast<std::size_t>(index);
}

void warn_no_such_row(const char* what) {
  qWarning("query: no such %s row; nothing changed", what);
}

[[nodiscard]] Query::RangeOutcome outcome_of(view::CustomRangeError error) {
  switch (error) {
    case view::CustomRangeError::out_of_bounds:
      return Query::RangeOutcome::OutOfBounds;
    case view::CustomRangeError::empty_or_inverted:
      return Query::RangeOutcome::EmptyOrInverted;
    case view::CustomRangeError::before_history:
      return Query::RangeOutcome::BeforeHistory;
    case view::CustomRangeError::after_today:
      return Query::RangeOutcome::AfterToday;
    case view::CustomRangeError::after_predictions:
      return Query::RangeOutcome::AfterPredictions;
  }
  std::unreachable();  // the switch is total
}

[[nodiscard]] qint64 ms_of(core::Time t) {
  return static_cast<qint64>(
      std::chrono::duration_cast<std::chrono::milliseconds>(
          t.time_since_epoch())
          .count());
}

/// The calendar's day 0.
[[nodiscard]] QDate epoch_day() { return QDate{1970, 1, 1}; }

/// Why a date field's text gives no instant.
enum class TextProblem : std::uint8_t {
  not_a_time,
  skipped,  ///< the clocks skip it: the hour lost in spring
};

/// The instant `text` names in `zone`, in milliseconds since the epoch. Of a
/// time that comes twice (the hour repeated in autumn) it is the first: Qt
/// reads a doubtful time as one from before the change.
[[nodiscard]] std::expected<qint64, TextProblem> read_instant(
    const QString& text, const QTimeZone& zone) {
  const auto wall = view::parse_civil_time(text.toStdString());
  if (not wall) {
    return std::unexpected{TextProblem::not_a_time};
  }
  const auto minutes = wall->time_of_day.count();
  constexpr int minutes_per_hour = 60;
  const QDate date{static_cast<int>(wall->date.year()),
                   static_cast<int>(static_cast<unsigned>(wall->date.month())),
                   static_cast<int>(static_cast<unsigned>(wall->date.day()))};
  const QTime time{static_cast<int>(minutes / minutes_per_hour),
                   static_cast<int>(minutes % minutes_per_hour)};
  const QDateTime t{date, time, zone};
  // Qt moves a time in the gap past it.
  if (not t.isValid() or t.date() != date or t.time() != time) {
    return std::unexpected{TextProblem::skipped};
  }
  return t.toMSecsSinceEpoch();
}

/// Why a CO-OPS station has no menus, as the Parameter field says it.
[[nodiscard]] QString unlisted_note(view::UnlistedReason reason) {
  switch (reason) {
    case view::UnlistedReason::no_catalog:
      return QStringLiteral("Waiting for the CO-OPS station list");
    case view::UnlistedReason::not_in_catalog:
      return QStringLiteral("Not in the CO-OPS station list");
    case view::UnlistedReason::offers_nothing:
      return QStringLiteral("No products offered");
  }
  std::unreachable();  // the switch is total
}

}  // namespace

Query::Query(const Selection& selection, const StationLayers& layers,
             const Clock& clock, const DisplaySetting& display, QObject* parent)
    : QObject{parent},
      selection_{&selection},
      layers_{&layers},
      clock_{&clock},
      display_{&display} {
  on_selection_changed();
  QObject::connect(selection_, &Selection::changed, this,
                   &Query::on_selection_changed);
  QObject::connect(layers_, &StationLayers::installed, this,
                   &Query::on_catalog_installed);
  // The range's texts are in the zone.
  QObject::connect(display_, &DisplaySetting::zoneChanged, this,
                   &Query::rangeChanged);
  QObject::connect(this, &Query::rangeChanged, this,
                   &Query::rangeLimitNoteChanged);
  QObject::connect(this, &Query::menusChanged, this,
                   &Query::rangeLimitNoteChanged);
  QObject::connect(this, &Query::choiceChanged, this,
                   &Query::rangeLimitNoteChanged);
}

Query::~Query() = default;

void Query::refresh_menus() {
  products_.set_menu(view::product_menu(request_.station));
  datums_.set_menu(view::datum_menu(request_.station));
}

void Query::set_station(view::StationChoice station) {
  request_.station = std::move(station);
  refresh_menus();
  Q_EMIT menusChanged();
  Q_EMIT choiceChanged();
}

void Query::on_selection_changed() {
  set_station(
      view::start_choice(selection_->current(), choice_catalog(*layers_)));
  Q_EMIT stationChanged();
}

void Query::on_catalog_installed(core::DataSource source) {
  if (source != core::DataSource::noaa_coops) {
    return;
  }
  const io::CoopsCatalog* const catalog = choice_catalog(*layers_);
  if (catalog == nullptr) {
    return;  // installed() follows an install; nothing to relist without it
  }
  view::StationChoice relisted = view::relist(request_.station, *catalog);
  if (relisted == request_.station) {
    return;
  }
  set_station(std::move(relisted));
  Q_EMIT requestEdited();
}

void Query::adopt(const core::StationId<core::provider::Usgs>& station,
                  core::usgs::SiteSeries site) {
  const auto today = std::chrono::floor<std::chrono::days>(clock_->now());
  if (auto adopted = view::adopt_series(request_.station, station,
                                        std::move(site), today)) {
    set_station(*std::move(adopted));
  }
}

void Query::announce(view::EditEffect effect, void (Query::*notify)(),
                     const char* what) {
  switch (effect) {
    case view::EditEffect::request_edited:
      refresh_menus();
      Q_EMIT(this->*notify)();
      Q_EMIT requestEdited();
      return;
    case view::EditEffect::display_changed:
      refresh_menus();
      Q_EMIT(this->*notify)();
      Q_EMIT displayChanged();
      return;
    case view::EditEffect::choice_changed:
      refresh_menus();
      Q_EMIT(this->*notify)();
      return;
    case view::EditEffect::no_such_row:
      warn_no_such_row(what);
      return;
    case view::EditEffect::unchanged:
      return;
  }
}

void Query::chooseRange(int row) {
  const auto r = row_from_qml_index(row);
  announce(
      r and *r < view::range_preset_table.size()
          ? view::set_range(request_,
                            view::range_of(view::range_preset_table[*r].preset))
          : view::EditEffect::no_such_row,
      &Query::rangeChanged, "range");
}

Query::RangeOutcome Query::setCustomRange(qint64 startMs, qint64 endMs) {
  const auto range =
      view::custom_range({.ms = startMs, .day = day_at(startMs)},
                         {.ms = endMs, .day = day_at(endMs)}, day_limits());
  if (not range) {
    return outcome_of(range.error());
  }
  announce(view::set_range(request_, *range), &Query::rangeChanged, "range");
  Q_EMIT fetchAsked();
  return RangeOutcome::Accepted;
}

void Query::chooseProduct(int row) {
  const auto r = row_from_qml_index(row);
  announce(
      r ? view::choose_product(request_, *r) : view::EditEffect::no_such_row,
      &Query::choiceChanged, "product");
}

void Query::chooseDatum(int row) {
  const auto r = row_from_qml_index(row);
  announce(r ? view::choose_datum(request_, *r) : view::EditEffect::no_such_row,
           &Query::choiceChanged, "datum");
}

std::optional<core::TimeRange> Query::covered() const {
  const auto range = core::range_at(request_.range, clock_->now());
  return range ? std::optional{*range} : std::nullopt;
}

QDateTime Query::zoned(qint64 ms) const {
  return QDateTime::fromMSecsSinceEpoch(ms, display_->time_zone());
}

std::chrono::sys_days Query::day_at(qint64 ms) const {
  return std::chrono::sys_days{
      std::chrono::days{epoch_day().daysTo(zoned(ms).date())}};
}

QString Query::bound_text(core::Time t, bool with_year) const {
  return zoned(ms_of(t)).toString(with_year
                                      ? QStringLiteral("MMM d, yyyy HH:mm")
                                      : QStringLiteral("MMM d, HH:mm"));
}

std::optional<view::Network> Query::network() const {
  return view::source_of(request_.station).and_then(&view::network_index);
}

view::DayLimits Query::day_limits() const {
  return view::day_limits(request_.station, day_at(ms_of(clock_->now())));
}

QStringList Query::rangeNames() {
  QStringList names;
  for (const std::string_view label : view::range_menu_labels) {
    names.push_back(text_of(label));
  }
  return names;
}

int Query::rangeIndex() const {
  return static_cast<int>(view::range_row(request_.range));
}

QString Query::rangeText() const {
  if (const auto preset = view::preset_of(request_.range)) {
    return text_of(view::info(*preset).label);
  }
  const auto range = covered();
  if (not range) {
    return text_of(view::custom_range_label);
  }
  // The days the range touches: one that ends at midnight does not touch
  // the day that begins there.
  const QDate first = zoned(ms_of(range->begin())).date();
  const QDate last = zoned(ms_of(range->end()) - 1).date();
  const int current = zoned(ms_of(clock_->now())).date().year();
  const bool years = first.year() != current or last.year() != current;
  const QString day = QStringLiteral("MMM d");
  const QString day_and_year = QStringLiteral("MMM d, yyyy");
  if (first == last) {
    return last.toString(years ? day_and_year : day);
  }
  // Within one month, the month once: "Aug 25 – 31, 2005".
  if (first.year() == last.year() and first.month() == last.month()) {
    return QStringLiteral("%1 – %2").arg(
        first.toString(day),
        last.toString(years ? QStringLiteral("d, yyyy") : QStringLiteral("d")));
  }
  return QStringLiteral("%1 – %2").arg(
      first.toString(first.year() == last.year() ? day : day_and_year),
      last.toString(years ? day_and_year : day));
}

QString Query::rangeDescription() const {
  QString name = rangeNames().at(rangeIndex());
  if (view::preset_of(request_.range)) {
    // No bounds: they move with the clock, and this text does not.
    return QStringLiteral("%1, up to now").arg(name);
  }
  const auto range = covered();
  if (not range) {
    return name;
  }
  return QStringLiteral("%1, %2 to %3 %4")
      .arg(name, bound_text(range->begin(), true),
           bound_text(range->end(), true),
           zoned(ms_of(range->end())).timeZoneAbbreviation());
}

QVariant Query::rangeStartMs() const {
  const auto range = covered();
  return range ? QVariant{ms_of(range->begin())} : QVariant{};
}

QVariant Query::rangeEndMs() const {
  const auto range = covered();
  return range ? QVariant{ms_of(range->end())} : QVariant{};
}

bool Query::rangeApplies() const { return network().has_value(); }

QString Query::rangeNote() const {
  return std::holds_alternative<view::ProjectStation>(request_.station)
             ? QStringLiteral("A file's series cover their own times")
             : QString{};
}

QString Query::rangeLimitNote() const {
  const auto range = covered();
  if (not range) {
    return {};
  }
  const view::DayLimits limits = day_limits();
  // One reason, the start's first.
  const auto problem =
      view::day_problem(day_at(ms_of(range->begin())), limits).or_else([&] {
        return view::day_problem(day_at(ms_of(range->end())), limits);
      });
  if (not problem) {
    return {};
  }
  // Under the bar the reason stands alone, so it says what is missing.
  return *problem == view::DayProblem::after_today
             ? QStringLiteral("No data after today")
             : note_of(*problem);
}

QVariant Query::earliestDay() const {
  const auto first = day_limits().earliest;
  return first ? QVariant{static_cast<int>(first->time_since_epoch().count())}
               : QVariant{};
}

int Query::latestDay() const {
  return static_cast<int>(
      view::latest_day(day_limits()).time_since_epoch().count());
}

QString Query::futureNote() const {
  switch (day_limits().horizon) {
    case view::Horizon::today:
      return note_of(view::DayProblem::after_today);
    case view::Horizon::predictions:
      return note_of(view::DayProblem::after_predictions);
  }
  std::unreachable();  // the switch is total
}

QString Query::note_of(view::DayProblem problem) const {
  switch (problem) {
    case view::DayProblem::before_history:
      return historyNote();
    case view::DayProblem::after_today:
      return QStringLiteral("After today");
    case view::DayProblem::after_predictions:
      return QStringLiteral("Predictions reach %1 years ahead")
          .arg(view::prediction_reach.count());
  }
  std::unreachable();  // the switch is total
}

QString Query::historyNote() const {
  const auto n = network();
  return n ? QString::fromStdString(
                 view::history_note(n->label(), view::history_limit(*n)))
           : QString{};
}

QStringList Query::presetSpans() const {
  const core::Time now = clock_->now();
  QStringList spans;
  for (const view::RangePresetInfo& row : view::range_preset_table) {
    const auto range = core::range_at(view::range_of(row.preset), now);
    spans.push_back(
        range
            ? QStringLiteral("%1 – now").arg(bound_text(range->begin(), false))
            : QString{});
  }
  return spans;
}

QVariant Query::parseInstant(const QString& text) const {
  const auto ms = read_instant(text, display_->time_zone());
  return ms ? QVariant{*ms} : QVariant{};
}

QString Query::textProblem(const QString& text) const {
  const auto ms = read_instant(text, display_->time_zone());
  if (ms) {
    return {};
  }
  switch (ms.error()) {
    case TextProblem::not_a_time:
      return QStringLiteral("Not a date and time");
    case TextProblem::skipped:
      return QStringLiteral("The clocks skip that time");
  }
  std::unreachable();  // the switch is total
}

QString Query::boundProblem(qint64 ms) const {
  const auto problem = view::day_problem(day_at(ms), day_limits());
  return problem ? note_of(*problem) : QString{};
}

QString Query::formatInstant(qint64 ms) const {
  const QDateTime t = zoned(ms);
  const QDate d = t.date();
  const QTime time = t.time();
  return QString::fromStdString(view::format_civil_time(
      {.date = std::chrono::year{d.year()} /
               std::chrono::month{static_cast<unsigned>(d.month())} /
               std::chrono::day{static_cast<unsigned>(d.day())},
       .time_of_day = std::chrono::hours{time.hour()} +
                      std::chrono::minutes{time.minute()}}));
}

int Query::dayOfInstant(qint64 ms) const {
  return static_cast<int>(day_at(ms).time_since_epoch().count());
}

qint64 Query::instantOnDay(int day, qint64 like) const {
  return QDateTime{epoch_day().addDays(day), zoned(like).time(),
                   display_->time_zone()}
      .toMSecsSinceEpoch();
}

qint64 Query::startOfDay(int day) const {
  return epoch_day()
      .addDays(day)
      .startOfDay(display_->time_zone())
      .toMSecsSinceEpoch();
}

qint64 Query::endOfDay(int day) const {
  const QTime last_minute{23, 59};
  return QDateTime{epoch_day().addDays(day), last_minute, display_->time_zone()}
      .toMSecsSinceEpoch();
}

int Query::today() const { return dayOfInstant(ms_of(clock_->now())); }

bool Query::seriesPending() const {
  return view::series_pending(request_.station);
}

QString Query::parameterNote() const {
  const view::StationChoice& station = request_.station;
  if (view::series_pending(station)) {
    return QStringLiteral("Loading the site's series…");
  }
  if (const auto* unlisted = std::get_if<view::CoopsUnlisted>(&station)) {
    return unlisted_note(unlisted->reason);
  }
  if (std::holds_alternative<view::ProjectStation>(station)) {
    return QStringLiteral("Every series of the file");
  }
  return {};
}

bool Query::datumApplies() const {
  return view::datum_applies(request_.station);
}

QString Query::datumNote() const {
  if (datums_.total() == 0 or datumApplies()) {
    return {};
  }
  return QStringLiteral("%1 takes no datum").arg(products_.chosenLabel());
}

}  // namespace mov::app

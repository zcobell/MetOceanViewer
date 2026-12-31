// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/run_options.hpp"

#include <QAbstractItemModel>
#include <QFileInfo>
#include <QLocale>
#include <QModelIndex>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QUrl>
#include <QVariant>
#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <filesystem>
#include <functional>
#include <iterator>
#include <optional>
#include <ranges>
#include <utility>
#include <variant>
#include <vector>

#include "mov/app/add_data.hpp"
#include "mov/app/clock.hpp"
#include "mov/app/import_words.hpp"
#include "mov/app/listed.hpp"
#include "mov/app/place_words.hpp"
#include "mov/app/run_words.hpp"
#include "mov/app/selected_file.hpp"
#include "mov/app/to_list.hpp"
#include "mov/app/to_qstring.hpp"
#include "mov/core/datum.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/time.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/fetch/describe.hpp"
#include "mov/io/adcirc_ascii.hpp"
#include "mov/io/adcirc_netcdf.hpp"
#include "mov/io/error.hpp"
#include "mov/io/projection.hpp"
#include "mov/io/warning.hpp"
#include "mov/view/add_data.hpp"
#include "mov/view/add_form.hpp"
#include "mov/view/civil_time.hpp"
#include "mov/view/layer_choices.hpp"
#include "mov/view/run_answers.hpp"
#include "mov/view/run_form.hpp"
#include "mov/view/run_sharing.hpp"

namespace mov::app {

namespace {

using view::AnsweredBy;
using view::AnswerState;
using view::RunForm;
using view::RunQuestion;

/// In the order of unitsNames.
constexpr std::array units_choices{io::AdcircUnits::metric,
                                   io::AdcircUnits::english};
/// In the order of shiftNames.
constexpr std::array shift_choices{view::ShiftMeant::time_zone,
                                   view::ShiftMeant::the_run};

/// "Sep 5, 2004 00:00".
[[nodiscard]] QString time_text(core::Time time) {
  const view::StartEntry entry = view::start_entry(time);
  return to_qstring(entry.date) + u' ' + to_qstring(entry.time);
}

/// `day` as the calendar counts them.
[[nodiscard]] int day_number(std::chrono::sys_days day) {
  return static_cast<int>(day.time_since_epoch().count());
}

/// `text` as a sentence of its own.
[[nodiscard]] QString sentence(QString text) {
  if (not text.isEmpty()) {
    text.front() = text.front().toUpper();
    text += u'.';
  }
  return text;
}
[[nodiscard]] QString error_text(const io::Error& error) {
  return sentence(to_qstring(fetch::describe(error)));
}

/// "WGS 84 (4326)".
[[nodiscard]] QString crs_text(const view::PlaceAnswer& places) {
  const QString number = QString::number(places.asked.crs.code());
  return places.crs ? QStringLiteral("%1 (%2)").arg(
                          to_qstring(places.crs->name), number)
                    : number;
}

/// Where the first station is, in the units of the file.
[[nodiscard]] QString grid_position(core::Xy at) {
  const QLocale locale;
  return QStringLiteral("%1 east, %2 north")
      .arg(locale.toString(at.x, 'f', 0), locale.toString(at.y, 'f', 0));
}
[[nodiscard]] QString degrees_position(core::Xy at) {
  const QLocale locale;
  return QStringLiteral("%1, %2").arg(locale.toString(at.x, 'f', 3),
                                      locale.toString(at.y, 'f', 3));
}

[[nodiscard]] QString fault_text(view::CrsFault fault,
                                 const view::PlaceAnswer& places) {
  using enum view::CrsFault;
  const core::Xy first = places.first.value_or(core::Xy{.x = 0.0, .y = 0.0});
  switch (fault) {
    case unknown:
      return QStringLiteral(
                 "No coordinate system of places on the ground has the "
                 "number %1.")
          .arg(places.asked.crs.code());
    case no_database:
      return QStringLiteral(
          "The list of coordinate systems is missing from this installation: "
          "only 4326 can be used.");
    case not_degrees:
      return QStringLiteral(
                 "%1 is in degrees, and the first station is at %2. That "
                 "looks like a grid: give its number, such as 26916 for UTM "
                 "zone 16N in m.")
          .arg(crs_text(places), grid_position(first));
    case not_a_grid:
      return QStringLiteral(
                 "%1 is a grid, and the first station is at %2. That looks "
                 "like longitude and latitude: 4326 is WGS 84.")
          .arg(crs_text(places), degrees_position(first));
    case no_place:
      break;
  }
  return QStringLiteral("Some of the stations have no place in %1.")
      .arg(crs_text(places));
}

/// The item of `choices` that a row of a list names; nullopt for no such row.
template <std::ranges::random_access_range R>
[[nodiscard]] std::optional<std::ranges::range_value_t<R>> item_at(
    const R& choices, int row) {
  return row >= 0 and std::cmp_less(row, std::ranges::size(choices))
             ? std::optional{choices[static_cast<std::size_t>(row)]}
             : std::nullopt;
}
template <std::ranges::random_access_range R, class T>
[[nodiscard]] int index_in(const R& choices, const T& choice) {
  return static_cast<int>(std::ranges::find(choices, choice) -
                          std::ranges::begin(choices));
}

[[nodiscard]] QString datum_text(const view::DatumAnswer& answer) {
  return answer.stated ? to_qstring(core::to_string(*answer.stated))
                       : QStringLiteral("Not stated");
}

/// "5 of its 12 stations are outside the area that NAD83 / UTM zone 15N
/// (26915) is for."
[[nodiscard]] QString outside_text(const view::PlaceAnswer& places) {
  const std::size_t all = places.stations.value_or(0);
  const QString which =
      places.outside == all
          ? QStringLiteral("Its stations are")
          : QStringLiteral("%1 of its %2 %3")
                .arg(
                    QLocale{}.toString(static_cast<qulonglong>(places.outside)),
                    run_words::stations(all),
                    places.outside == 1 ? QStringLiteral("is")
                                        : QStringLiteral("are"));
  return QStringLiteral("%1 outside the area that %2 is for.")
      .arg(which, crs_text(places));
}

/// Whether the file of `form` says the answer to `question` itself.
[[nodiscard]] bool says(const RunForm& form, RunQuestion question) {
  return question == RunQuestion::crs and form.run.crs.by == AnsweredBy::file;
}

/// What the line of the shared answers calls the answer to `question`.
[[nodiscard]] QString part_name(RunQuestion question) {
  switch (question) {
    case RunQuestion::crs:
      return QStringLiteral("grid");
    case RunQuestion::units:
      return QStringLiteral("units");
    case RunQuestion::datum:
      return QStringLiteral("datum");
    case RunQuestion::cold_start:
      return QStringLiteral("start");
    case RunQuestion::time_shift:
      return QStringLiteral("shift in time");
    case RunQuestion::station_file:
      break;
  }
  return QStringLiteral("station file");
}
/// The answer to `question` in `given`; empty for none.
[[nodiscard]] QString value_text(const view::RunAnswers& given,
                                 RunQuestion question) {
  switch (question) {
    case RunQuestion::crs: {
      const QString number = to_qstring(given.crs.value).trimmed();
      return number.isEmpty() ? QString{}
                              : QStringLiteral("EPSG %1").arg(number);
    }
    case RunQuestion::units:
      if (not given.units) {
        return {};
      }
      return given.units->value == io::AdcircUnits::english
                 ? QStringLiteral("English units")
                 : QStringLiteral("metric units");
    case RunQuestion::datum:
      if (not given.datum) {
        return {};
      }
      return given.datum->value.stated ? datum_text(given.datum->value)
                                       : QStringLiteral("datum not stated");
    case RunQuestion::cold_start: {
      const view::StartEntry& start = given.start.value;
      return start.date.empty()
                 ? QString{}
                 : QStringLiteral("%1 %2 UTC")
                       .arg(to_qstring(start.date), to_qstring(start.time));
    }
    case RunQuestion::station_file:
    case RunQuestion::time_shift:  // no answer of the run: one file's alone
      break;
  }
  return {};
}

}  // namespace

RunOptions::RunOptions(AddFileListModel& files, SelectedFile& selected,
                       const Clock& clock, QObject* parent)
    : QObject{parent}, files_{files}, selected_{selected}, clock_{clock} {
  QObject::connect(&selected_, &SelectedFile::changed, this,
                   &RunOptions::changed);
  // The other files are named too. A change that the selected one has a part in
  // is told by it, and so is the end of any.
  QObject::connect(&files_, &QAbstractItemModel::dataChanged, this,
                   [this](const QModelIndex& first, const QModelIndex& last) {
                     const int row = selected_.row();
                     if (row < first.row() or last.row() < row) {
                       Q_EMIT changed();
                     }
                   });
}

RunOptions::~RunOptions() = default;

const RunForm* RunOptions::form() const {
  const view::AddForm* const asked = selected_.form();
  return asked != nullptr ? std::get_if<RunForm>(asked) : nullptr;
}
const view::AsciiRun* RunOptions::ascii_run() const {
  const RunForm* const now = form();
  return now != nullptr ? std::get_if<view::AsciiRun>(&now->file) : nullptr;
}
const view::PlaceAnswer* RunOptions::last_places() const {
  const RunForm* const now = form();
  return now != nullptr and now->places ? &*now->places : nullptr;
}

QString RunOptions::refusal(RunQuestion question) const {
  const RunForm* const now = form();
  return now != nullptr and now->refused and now->refused->question == question
             ? error_text(now->refused->error)
             : QString{};
}

// ---- What the user enters ----

void RunOptions::edit(const std::function<void(RunForm&)>& change) {
  const RunForm* const now = form();
  if (now == nullptr) {
    return;
  }
  RunForm next = *now;
  change(next);
  next = view::without_mended(std::move(next), *now);
  if (next == *now) {
    return;
  }
  if (next.run != now->run and share()) {
    hand_over(next);
  } else {
    selected_.change_form(std::move(next));
  }
}

void RunOptions::hand_over(const RunForm& form) {
  const AddFile* const selected = selected_.file();
  if (selected == nullptr) {
    return;
  }
  if (selected->seed) {
    selected_.change_form(form);  // it gives nothing
    return;
  }
  sharing_.entered(form);
  const view::RunAnswers given = view::given_in(form);
  files_.update_each([&, key = selected->key](AddFile& file) {
    if (file.key == key) {
      file.form = form;
    } else if (const RunForm* const asked = run_asked(file);
               asked != nullptr and not file.seed) {
      file.form = view::with_answers_of(*asked, given);
    }
  });
}

void RunOptions::added(const AddFile& file) {
  if (const RunForm* const run = run_asked(file);
      run != nullptr and not file.seed) {
    sharing_.added(*run);
  }
}

void RunOptions::closed() {
  sharing_.closed();
  Q_EMIT changed();
}

void RunOptions::setShare(bool share) {
  if (this->share() == share) {
    return;
  }
  sharing_.set_on(share);
  if (const RunForm* const now = form(); now != nullptr and share) {
    hand_over(RunForm{*now});
  }
  Q_EMIT changed();
}

void RunOptions::chooseKind(int row) {
  const view::AsciiRun* const run = ascii_run();
  const auto kind =
      run != nullptr ? item_at(view::kinds_of(run->found.header.columns), row)
                     : std::nullopt;
  if (kind) {
    edit([&](RunForm& next) {
      std::get<view::AsciiRun>(next.file).kind = *kind;
    });
  }
}

void RunOptions::chooseUnits(int row) {
  if (const auto units = item_at(units_choices, row); units and ascii()) {
    edit([&](RunForm& next) {
      next.run.units = view::Answer{.value = *units, .by = AnsweredBy::user};
    });
  }
}

void RunOptions::chooseDatum(int row) {
  const auto choose = [this](view::DatumAnswer datum) {
    edit([&](RunForm& next) {
      next.run.datum = view::Answer{.value = datum, .by = AnsweredBy::user};
    });
  };
  if (row == 0) {
    choose({});
  } else if (const auto datum = item_at(view::datum_choices, row - 1)) {
    choose({.stated = datum});
  }
}

void RunOptions::chooseShift(int row) {
  if (const auto meant = item_at(shift_choices, row); meant and asksShift()) {
    edit([&](RunForm& next) {
      next.shift = view::ImportedShift{.by = next.shift->by, .meant = meant};
    });
  }
}

void RunOptions::chooseStationFile(const QUrl& url) {
  if (not url.isLocalFile() or not ascii()) {
    return;
  }
  edit([&](RunForm& next) {
    std::get<view::AsciiRun>(next.file).station_file =
        std::filesystem::path{url.toLocalFile().toStdU16String()};
    // The same file chosen again may have been mended.
    next.places.reset();
    next.refused.reset();
  });
}

void RunOptions::setCrs(const QString& text) {
  edit([&](RunForm& next) {
    next.run.crs = {.value = text.toStdString(), .by = AnsweredBy::user};
  });
}

void RunOptions::setExchanged(bool exchanged) {
  if (active() and exchanged != this->exchanged()) {
    edit([&](RunForm& next) {
      next.axes =
          exchanged ? io::AxisOrder::exchanged : io::AxisOrder::as_written;
    });
  }
}

void RunOptions::setStartDate(const QString& text) {
  edit([&](RunForm& next) {
    next.run.start.value.date = text.toStdString();
    next.run.start.by = AnsweredBy::user;
  });
}
void RunOptions::setStartTime(const QString& text) {
  edit([&](RunForm& next) {
    next.run.start.value.time = text.toStdString();
    next.run.start.by = AnsweredBy::user;
  });
}

// ---- What the pane shows ----

QStringList RunOptions::kindNames() const {
  const view::AsciiRun* const run = ascii_run();
  return run == nullptr
             ? QStringList{}
             : to_list(view::kinds_of(run->found.header.columns) |
                       std::views::transform([](io::AdcircKind kind) {
                         return to_qstring(view::kind_label(kind));
                       }));
}
int RunOptions::kindIndex() const {
  const view::AsciiRun* const run = ascii_run();
  return run == nullptr
             ? 0
             : index_in(view::kinds_of(run->found.header.columns), run->kind);
}

QString RunOptions::stationFile() const {
  const view::AsciiRun* const run = ascii_run();
  return run != nullptr and run->station_file
             ? QFileInfo{QString::fromStdU16String(
                             run->station_file->u16string())}
                   .fileName()
             : QString{};
}
QString RunOptions::stationFileHint() const {
  const view::AsciiRun* const run = ascii_run();
  if (run == nullptr) {
    return {};
  }
  if (not run->station_file) {
    return QStringLiteral(
        "The run's list of the stations of this kind of output, such as "
        "elev_stat.151.");
  }
  const view::PlaceAnswer* const places = view::places_of(*form());
  return places != nullptr and places->stations
             ? QStringLiteral("%1, as many as the file has")
                   .arg(run_words::stations(*places->stations))
             : QString{};
}
QString RunOptions::stationFileProblem() const {
  if (const QString refused = refusal(RunQuestion::station_file);
      not refused.isEmpty()) {
    return refused;
  }
  const RunForm* const now = form();
  if (now == nullptr or
      view::state_of(*now, RunQuestion::station_file) != AnswerState::wrong) {
    return {};
  }
  const view::PlaceAnswer& places = *view::places_of(*now);
  if (places.fault) {
    if (const auto* const error = std::get_if<io::Error>(&*places.fault)) {
      return error_text(*error);
    }
  }
  return QStringLiteral("It has %1, and the output has %2.")
      .arg(run_words::stations(places.stations.value_or(0)),
           QLocale{}.toString(
               static_cast<qulonglong>(view::station_count_of(*now))));
}

QStringList RunOptions::unitsNames() {
  return {QStringLiteral("Metric"), QStringLiteral("English")};
}
int RunOptions::unitsIndex() const {
  const auto units = ascii() ? view::units_of(*form()) : std::nullopt;
  return units ? index_in(units_choices, units->value) : -1;
}

QString RunOptions::crs() const {
  const RunForm* const now = form();
  return now != nullptr ? to_qstring(now->run.crs.value) : QString{};
}
QString RunOptions::crsHint() const {
  const RunForm* const now = form();
  if (now == nullptr) {
    return {};
  }
  if (view::state_of(*now, RunQuestion::crs) == AnswerState::checking) {
    return selected_.file()->look == LookState::not_responding
               ? QStringLiteral("The file with the stations isn't responding.")
               : QStringLiteral("Looking at the stations…");
  }
  const view::PlaceAnswer* const places = view::places_of(*now);
  if (places == nullptr or places->fault or not places->crs) {
    return {};
  }
  const QString name = to_qstring(places->crs->name);
  return places->placed ? QStringLiteral("%1. The first station is at %2.")
                              .arg(name, place_words::position(*places->placed))
                        : name;
}
QString RunOptions::crsProblem() const {
  if (const QString refused = refusal(RunQuestion::crs);
      not refused.isEmpty()) {
    return refused;
  }
  const RunForm* const now = form();
  if (now == nullptr or
      view::state_of(*now, RunQuestion::crs) != AnswerState::wrong) {
    return {};
  }
  const view::PlaceAnswer* const places = view::places_of(*now);
  if (places == nullptr or not places->fault) {
    return QStringLiteral(
        "Give the number of the coordinate system, such as 4326.");
  }
  return std::visit(
      core::Overloaded{
          [&](view::CrsFault fault) { return fault_text(fault, *places); },
          [](const io::Error& error) { return error_text(error); }},
      *places->fault);
}
QString RunOptions::placeWarning() const {
  const RunForm* const now = form();
  const view::PlaceAnswer* const places =
      now != nullptr ? view::places_of(*now) : nullptr;
  if (places == nullptr) {
    return {};
  }
  QStringList lines = to_list(
      places->doubts | std::views::transform([](const io::Warning& doubt) {
        return sentence(to_qstring(fetch::describe(doubt)));
      }));
  if (places->outside > 0) {
    lines << outside_text(*places);
  }
  return lines.join(u'\n');
}

bool RunOptions::offersExchange() const {
  const RunForm* const now = form();
  // By the last answer: the box stays while the next one is looked for.
  const view::PlaceAnswer* const places = last_places();
  return now != nullptr and (now->axes != io::AxisOrder::automatic or
                             (places != nullptr and places->either_order));
}
bool RunOptions::exchanged() const {
  const RunForm* const now = form();
  if (now == nullptr) {
    return false;
  }
  const view::PlaceAnswer* const places = last_places();
  return now->axes == io::AxisOrder::automatic
             ? places != nullptr and places->exchanged
             : now->axes == io::AxisOrder::exchanged;
}

bool RunOptions::asksDatum() const {
  return active() and view::is_asked(*form(), RunQuestion::datum);
}
QStringList RunOptions::datumNames() {
  QStringList names{datum_text({})};
  names += to_list(view::datum_choices |
                   std::views::transform([](core::VerticalDatum datum) {
                     return datum_text({datum});
                   }));
  return names;
}
int RunOptions::datumIndex() const {
  const RunForm* const now = form();
  if (now == nullptr or not now->run.datum) {
    return -1;
  }
  const auto& stated = now->run.datum->value.stated;
  return stated ? index_in(view::datum_choices, *stated) + 1 : 0;
}

bool RunOptions::asksStart() const {
  return active() and view::is_asked(*form(), RunQuestion::cold_start);
}
QString RunOptions::statedStart() const {
  const auto start =
      active() ? view::own_start(*form()) : std::optional<core::Time>{};
  return start
             ? QStringLiteral("%1 UTC, as the file says").arg(time_text(*start))
             : QString{};
}
QString RunOptions::startDate() const {
  const RunForm* const now = form();
  return now != nullptr ? to_qstring(now->run.start.value.date) : QString{};
}
QVariant RunOptions::startDay() const {
  const auto typed = view::parse_civil_time(startDate().toStdString());
  return typed ? QVariant{day_number(std::chrono::sys_days{typed->date})}
               : QVariant{};
}
QString RunOptions::dayText(int day) {
  const core::Time midnight = std::chrono::sys_days{std::chrono::days{day}};
  return to_qstring(view::start_entry(midnight).date);
}
int RunOptions::today() const {
  return day_number(std::chrono::floor<std::chrono::days>(clock_.now()));
}
QString RunOptions::startTime() const {
  const RunForm* const now = form();
  return now != nullptr ? to_qstring(now->run.start.value.time) : QString{};
}
QString RunOptions::startHint() const {
  const auto cover =
      active() ? view::cover_of(*form()) : std::optional<view::Cover>{};
  return cover ? QStringLiteral("The data then cover %1 to %2.")
                     .arg(time_text(cover->first), time_text(cover->last))
               : QString{};
}
QString RunOptions::startProblem() const {
  if (const QString refused = refusal(RunQuestion::cold_start);
      not refused.isEmpty()) {
    return refused;
  }
  const RunForm* const now = form();
  if (now == nullptr or
      view::state_of(*now, RunQuestion::cold_start) != AnswerState::wrong) {
    return {};
  }
  return view::start_of(*now)
             ? QStringLiteral(
                   "From this start, the times of the file are out of range.")
             : QStringLiteral(
                   "This is no date and time. Write Sep 5, 2004 and 00:00.");
}

const view::ImportedShift* RunOptions::asked_shift() const {
  if (not active() or not view::is_asked(*form(), RunQuestion::time_shift)) {
    return nullptr;
  }
  const auto& shift = form()->shift;
  return shift ? &*shift : nullptr;
}
bool RunOptions::asksShift() const { return asked_shift() != nullptr; }
QString RunOptions::shiftQuestion() const {
  const view::ImportedShift* const shift = asked_shift();
  return shift != nullptr ? import_words::shift_question(QLocale{}, shift->by)
                          : QString{};
}
QStringList RunOptions::shiftNames() {
  return {QStringLiteral("Yes, it corrected the time zone"),
          QStringLiteral("No, it moved the run")};
}
QStringList RunOptions::shiftHints() const {
  const view::ImportedShift* const shift = asked_shift();
  const auto start =
      shift != nullptr ? view::start_of(*form()) : std::optional<core::Time>{};
  if (not start) {
    return {QStringLiteral("The run is not shifted here."),
            QStringLiteral("The run is shifted here too.")};
  }
  return {QStringLiteral("The run starts on %1 UTC.").arg(time_text(*start)),
          QStringLiteral("The run starts on %1 UTC.")
              .arg(time_text(*start + shift->by))};
}
int RunOptions::shiftIndex() const {
  const view::ImportedShift* const shift = asked_shift();
  const auto meant = shift != nullptr ? shift->meant : std::nullopt;
  return meant ? index_in(shift_choices, *meant) : -1;
}

// ---- The other files of the run ----

bool RunOptions::is_other(const AddFile& file) const {
  const AddFile* const selected = selected_.file();
  return selected != nullptr and not selected->seed and
         file.key != selected->key and not file.seed and
         run_asked(file) != nullptr;
}

std::vector<const AddFile*> RunOptions::others() const {
  if (not active()) {
    return {};
  }
  return core::to_vector(
      std::as_const(files_).files() |
      std::views::filter(
          [this](const AddFile& file) { return is_other(file); }) |
      std::views::transform([](const AddFile& file) { return &file; }));
}

std::vector<RunQuestion> RunOptions::shared_parts() const {
  const std::vector<const AddFile*> files = others();
  if (files.empty()) {
    return {};
  }
  const RunForm& now = *form();
  return core::to_vector(
      view::run_questions | std::views::filter([&](RunQuestion question) {
        return question != RunQuestion::station_file and
               question != RunQuestion::time_shift and
               view::is_asked(now, question) and
               std::ranges::any_of(files, [&](const AddFile* file) {
                 const RunForm& asked = *run_asked(*file);
                 return view::is_asked(asked, question) and
                        not says(asked, question);
               });
      }));
}

QString RunOptions::shareText() const {
  const std::vector<RunQuestion> parts = shared_parts();
  if (parts.empty()) {
    return {};
  }
  const QString what = QStringLiteral("the %1").arg(
      listed(to_list(parts | std::views::transform(&part_name))));
  const std::vector<const AddFile*> files = others();
  return files.size() == 1
             ? QStringLiteral("Use %1 for %2 too")
                   .arg(what, files.front()->name)
             : QStringLiteral("Use %1 for the %2 other ADCIRC files too")
                   .arg(what)
                   .arg(files.size());
}

QString RunOptions::shareValues() const {
  const std::vector<RunQuestion> parts = shared_parts();
  if (parts.empty()) {
    return {};
  }
  const view::RunAnswers given = view::given_in(*form());
  QStringList values =
      to_list(parts | std::views::transform([&](RunQuestion question) {
                return value_text(given, question);
              }));
  values.removeAll(QString{});
  return values.join(QStringLiteral(" · "));
}

}  // namespace mov::app

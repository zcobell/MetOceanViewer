// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/run_options.hpp"

#include <QFileInfo>
#include <QLocale>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QUrl>
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <iterator>
#include <optional>
#include <ranges>
#include <utility>
#include <variant>
#include <vector>

#include "mov/app/add_data.hpp"
#include "mov/app/layer_words.hpp"
#include "mov/app/place_words.hpp"
#include "mov/app/selected_file.hpp"
#include "mov/app/to_list.hpp"
#include "mov/app/to_qstring.hpp"
#include "mov/core/datum.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/time.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/core/units.hpp"
#include "mov/fetch/describe.hpp"
#include "mov/io/adcirc_ascii.hpp"
#include "mov/io/adcirc_netcdf.hpp"
#include "mov/io/error.hpp"
#include "mov/io/projection.hpp"
#include "mov/io/warning.hpp"
#include "mov/view/add_data.hpp"
#include "mov/view/add_form.hpp"
#include "mov/view/layer_choices.hpp"
#include "mov/view/run_form.hpp"

namespace mov::app {

namespace {

using view::OptionState;
using view::RunForm;
using view::RunOption;

constexpr std::array height_units{core::LengthUnit::meter,
                                  core::LengthUnit::foot};

/// "Sep 5, 2004 00:00".
[[nodiscard]] QString time_text(core::Time time) {
  const view::StartEntry entry = view::start_entry(time);
  return to_qstring(entry.date) + u' ' + to_qstring(entry.time);
}

[[nodiscard]] QString count_text(std::size_t count, const QString& one,
                                 const QString& several) {
  return QStringLiteral("%1 %2").arg(
      QLocale{}.toString(static_cast<qulonglong>(count)),
      count == 1 ? one : several);
}
[[nodiscard]] QString stations_text(std::size_t count) {
  return count_text(count, QStringLiteral("station"),
                    QStringLiteral("stations"));
}

/// ", 30 min apart"; empty for less than two times.
[[nodiscard]] QString interval_text(const io::AdcircSteps& steps) {
  if (steps.count < 2 or not steps.first or not steps.last or
      *steps.last <= *steps.first) {
    return {};
  }
  const auto interval =
      (*steps.last - *steps.first) / static_cast<qint64>(steps.count - 1);
  return QStringLiteral(", %1 apart")
      .arg(layer_words::length_of_time(QLocale{}, interval));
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
[[nodiscard]] int row_of(const R& choices, const T& choice) {
  return static_cast<int>(std::ranges::find(choices, choice) -
                          std::ranges::begin(choices));
}

[[nodiscard]] QString datum_text(const view::DatumAnswer& answer) {
  return answer.stated ? to_qstring(core::to_string(*answer.stated))
                       : QStringLiteral("Not stated");
}

/// The form of a run that `file` asks; null for a file that asks none.
[[nodiscard]] const RunForm* run_asked(const AddFile& file) {
  return file.status == view::AddStatus::needs_options and file.form
             ? std::get_if<RunForm>(&*file.form)
             : nullptr;
}

}  // namespace

RunOptions::RunOptions(AddFileListModel& files, SelectedFile& selected,
                       QObject* parent)
    : QObject{parent}, files_{files}, selected_{selected} {
  QObject::connect(&selected_, &SelectedFile::changed, this,
                   &RunOptions::changed);
  // The other files are named too.
  QObject::connect(&files_, &QAbstractItemModel::dataChanged, this,
                   &RunOptions::changed);
  QObject::connect(&files_, &QAbstractItemModel::rowsRemoved, this,
                   &RunOptions::changed);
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
const view::NetcdfRun* RunOptions::netcdf_run() const {
  const RunForm* const now = form();
  return now != nullptr ? std::get_if<view::NetcdfRun>(&now->file) : nullptr;
}

QString RunOptions::refusal(RunOption option) const {
  const RunForm* const now = form();
  return now != nullptr and now->refused and now->refused->option == option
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
  next.refused.reset();
  if (next == *now) {
    return;
  }
  const bool answers = next.run != now->run;
  if (answers) {
    entered_ = next.run;
  }
  selected_.change_form(std::move(next));
  if (answers) {
    hand_over();
  }
}

void RunOptions::hand_over() {
  const RunForm* const now = form();
  if (now == nullptr or not share_) {
    return;
  }
  const view::RunAnswers answers = now->run;
  const auto keys =
      core::to_vector(others() | std::views::transform([](const AddFile* file) {
                        return file->key;
                      }));
  std::ranges::for_each(keys, [&](std::uint64_t key) {
    AddFile* const file = files_.find(key);
    const RunForm* const asked = file != nullptr ? run_asked(*file) : nullptr;
    if (asked != nullptr and asked->run != answers) {
      file->form = with_answers_of(*asked, answers);
      files_.changed(key);
    }
  });
  Q_EMIT handedOver();
}

RunForm RunOptions::shared_with(RunForm form) const {
  return share_ and entered_ ? with_answers_of(std::move(form), *entered_)
                             : form;
}

void RunOptions::forget() {
  share_ = true;
  entered_.reset();
  Q_EMIT changed();
}

void RunOptions::setShare(bool share) {
  if (share_ == share) {
    return;
  }
  share_ = share;
  hand_over();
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

void RunOptions::chooseUnit(int row) {
  if (const auto unit = item_at(height_units, row); unit and ascii()) {
    edit([&](RunForm& next) {
      std::get<view::AsciiRun>(next.file).heights = *unit;
    });
  }
}

void RunOptions::chooseDatum(int row) {
  if (row == 0) {
    edit([](RunForm& next) { next.run.datum = view::DatumAnswer{}; });
  } else if (const auto datum = item_at(view::datum_choices, row - 1)) {
    edit([&](RunForm& next) {
      next.run.datum = view::DatumAnswer{.stated = datum};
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
  });
}

void RunOptions::setCrs(const QString& text) {
  edit([&](RunForm& next) { next.run.crs = text.toStdString(); });
}

void RunOptions::setExchanged(bool exchanged) {
  if (netcdf_run() != nullptr and exchanged != this->exchanged()) {
    edit([&](RunForm& next) {
      std::get<view::NetcdfRun>(next.file).axes =
          exchanged ? io::AxisOrder::exchanged : io::AxisOrder::as_written;
    });
  }
}

void RunOptions::setStartDate(const QString& text) {
  edit([&](RunForm& next) { next.run.start.date = text.toStdString(); });
}
void RunOptions::setStartTime(const QString& text) {
  edit([&](RunForm& next) { next.run.start.time = text.toStdString(); });
}

// ---- What the pane shows ----

QString RunOptions::facts() const {
  const RunForm* const now = form();
  if (now == nullptr) {
    return {};
  }
  const io::AdcircSteps& steps = view::steps_of(*now);
  return QStringLiteral("%1 · %2%3")
      .arg(stations_text(view::station_count_of(*now)),
           count_text(steps.count, QStringLiteral("time"),
                      QStringLiteral("times")),
           interval_text(steps));
}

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
             : row_of(view::kinds_of(run->found.header.columns), run->kind);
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
                   .arg(stations_text(*places->stations))
             : QString{};
}
QString RunOptions::stationFileProblem() const {
  if (const QString refused = refusal(RunOption::station_file);
      not refused.isEmpty()) {
    return refused;
  }
  const RunForm* const now = form();
  if (now == nullptr or
      view::state_of(*now, RunOption::station_file) != OptionState::wrong) {
    return {};
  }
  const view::PlaceAnswer& places = *view::places_of(*now);
  if (places.fault) {
    if (const auto* const error = std::get_if<io::Error>(&*places.fault)) {
      return error_text(*error);
    }
  }
  return QStringLiteral("It has %1, and the output has %2.")
      .arg(stations_text(places.stations.value_or(0)),
           QLocale{}.toString(
               static_cast<qulonglong>(view::station_count_of(*now))));
}

bool RunOptions::asksUnit() const {
  return ascii() and view::holds_heights(*form());
}
QStringList RunOptions::unitNames() {
  return to_list(height_units | std::views::transform([](core::LengthUnit u) {
                   return to_qstring(core::symbol(u));
                 }));
}
int RunOptions::unitIndex() const {
  const view::AsciiRun* const run = ascii_run();
  return run != nullptr ? row_of(height_units, run->heights) : 0;
}

QString RunOptions::crs() const {
  const RunForm* const now = form();
  return now != nullptr ? to_qstring(now->run.crs) : QString{};
}
QString RunOptions::crsHint() const {
  const RunForm* const now = form();
  const view::PlaceAnswer* const places =
      now != nullptr ? view::places_of(*now) : nullptr;
  if (places == nullptr or places->fault or not places->crs) {
    return {};
  }
  const QString name = to_qstring(places->crs->name);
  return places->placed ? QStringLiteral("%1. The first station is at %2.")
                              .arg(name, place_words::position(*places->placed))
                        : name;
}
QString RunOptions::crsProblem() const {
  if (const QString refused = refusal(RunOption::crs); not refused.isEmpty()) {
    return refused;
  }
  const RunForm* const now = form();
  if (now == nullptr or
      view::state_of(*now, RunOption::crs) != OptionState::wrong) {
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
  return to_list(places->doubts |
                 std::views::transform([](const io::Warning& doubt) {
                   return sentence(to_qstring(fetch::describe(doubt)));
                 }))
      .join(u'\n');
}

bool RunOptions::offersExchange() const {
  const view::NetcdfRun* const run = netcdf_run();
  if (run == nullptr) {
    return false;
  }
  const view::PlaceAnswer* const places = view::places_of(*form());
  // Two coordinates of a grid cannot be told apart, nor are they exchanged by
  // any program.
  const bool degrees = places == nullptr or not places->crs or
                       places->crs->kind == io::CrsKind::geographic;
  return degrees and
         (run->found.either_order or run->axes != io::AxisOrder::automatic);
}
bool RunOptions::exchanged() const {
  const view::NetcdfRun* const run = netcdf_run();
  if (run == nullptr) {
    return false;
  }
  const view::PlaceAnswer* const places = view::places_of(*form());
  return run->axes == io::AxisOrder::automatic
             ? places != nullptr and places->exchanged
             : run->axes == io::AxisOrder::exchanged;
}

bool RunOptions::asksDatum() const {
  return active() and view::kind_of(*form()) == io::AdcircKind::elevation;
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
  return now->run.datum->stated
             ? row_of(view::datum_choices, *now->run.datum->stated) + 1
             : 0;
}

bool RunOptions::asksStart() const {
  return active() and not view::own_start(*form());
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
  return now != nullptr ? to_qstring(now->run.start.date) : QString{};
}
QString RunOptions::startTime() const {
  const RunForm* const now = form();
  return now != nullptr ? to_qstring(now->run.start.time) : QString{};
}
QString RunOptions::startHint() const {
  const auto cover =
      active() ? view::cover_of(*form()) : std::optional<view::Cover>{};
  return cover ? QStringLiteral("The data then cover %1 to %2.")
                     .arg(time_text(cover->first), time_text(cover->last))
               : QString{};
}
QString RunOptions::startProblem() const {
  if (const QString refused = refusal(RunOption::cold_start);
      not refused.isEmpty()) {
    return refused;
  }
  const RunForm* const now = form();
  if (now == nullptr or
      view::state_of(*now, RunOption::cold_start) != OptionState::wrong) {
    return {};
  }
  return view::start_of(*now)
             ? QStringLiteral(
                   "From this start, the times of the file are out of range.")
             : QStringLiteral(
                   "This is no date and time. Write Sep 5, 2004 and 00:00.");
}

// ---- The other files of the run ----

std::vector<const AddFile*> RunOptions::others() const {
  if (not active()) {
    return {};
  }
  const RunForm* const now = form();
  return core::to_vector(
      std::as_const(files_).files() |
      std::views::filter([now](const AddFile& file) {
        const RunForm* const asked = run_asked(file);
        return asked != nullptr and asked != now;
      }) |
      std::views::transform([](const AddFile& file) { return &file; }));
}

RunOptions::Shared RunOptions::shared_parts() const {
  const auto forms =
      core::to_vector(others() | std::views::transform([](const AddFile* file) {
                        return run_asked(*file);
                      }));
  return {.datum = std::ranges::contains(
              forms, io::AdcircKind::elevation,
              [](const RunForm* form) { return view::kind_of(*form); }),
          .start = std::ranges::any_of(forms, [](const RunForm* form) {
            return not view::own_start(*form);
          })};
}

QString RunOptions::shareText() const {
  const std::vector<const AddFile*> files = others();
  if (files.empty()) {
    return {};
  }
  const Shared parts = shared_parts();
  const QString what = parts.datum and parts.start
                           ? QStringLiteral("the grid, datum and start")
                       : parts.datum ? QStringLiteral("the grid and datum")
                       : parts.start ? QStringLiteral("the grid and start")
                                     : QStringLiteral("the grid");
  return files.size() == 1
             ? QStringLiteral("Use %1 for %2 too")
                   .arg(what, files.front()->name)
             : QStringLiteral("Use %1 for the %2 other ADCIRC files too")
                   .arg(what)
                   .arg(files.size());
}

QString RunOptions::shareValues() const {
  const RunForm* const now = form();
  if (now == nullptr or others().empty()) {
    return {};
  }
  const Shared parts = shared_parts();
  QStringList values;
  if (view::crs_of(*now)) {
    values << QStringLiteral("EPSG %1").arg(crs().trimmed());
  }
  if (parts.datum and now->run.datum) {
    values << (now->run.datum->stated ? datum_text(*now->run.datum)
                                      : QStringLiteral("datum not stated"));
  }
  if (parts.start and not now->run.start.date.empty()) {
    values << QStringLiteral("%1 %2 UTC").arg(startDate(), startTime());
  }
  return values.join(QStringLiteral(" · "));
}

}  // namespace mov::app

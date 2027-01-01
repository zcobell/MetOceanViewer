// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/all_stations.hpp"

#include <QFuture>
#include <QLocale>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QThreadPool>
#include <QTimeZone>
#include <QUrl>
#include <QVariant>
#include <algorithm>
#include <chrono>
#include <cstddef>
#include <expected>
#include <functional>
#include <memory>
#include <optional>
#include <ostream>
#include <ranges>
#include <span>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "mov/app/all_stations_job.hpp"
#include "mov/app/all_stations_plan.hpp"
#include "mov/app/all_stations_rows.hpp"
#include "mov/app/all_stations_table.hpp"
#include "mov/app/comparison_reason.hpp"
#include "mov/app/comparison_words.hpp"
#include "mov/app/details_words.hpp"
#include "mov/app/display_setting.hpp"
#include "mov/app/file_saver.hpp"
#include "mov/app/instant_text.hpp"
#include "mov/app/layer_key.hpp"
#include "mov/app/project_layer.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/query.hpp"
#include "mov/app/range_field.hpp"
#include "mov/app/run_pairs.hpp"
#include "mov/app/saved_answers.hpp"
#include "mov/app/selection.hpp"
#include "mov/app/to_qstring.hpp"
#include "mov/core/datum.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/stop_token.hpp"
#include "mov/core/time.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/fetch/error.hpp"
#include "mov/fetch/estimate.hpp"
#include "mov/fetch/policy.hpp"
#include "mov/io/skill_csv.hpp"
#include "mov/providers/guarded.hpp"
#include "mov/providers/take_finished.hpp"
#include "mov/view/export.hpp"
#include "mov/view/pairing.hpp"

namespace mov::app {

namespace {

/// The requests of `all` in words: "1,200 downloads, about 4 min".
[[nodiscard]] QString downloads_words(const fetch::RequestsByHost& all) {
  const std::size_t count = fetch::requests_in(all);
  if (count == 0) {
    return QStringLiteral("Nothing to download");
  }
  const QString downloads =
      count == 1
          ? QStringLiteral("1 download")
          : QStringLiteral("%1 downloads").arg(QLocale{}.toString(count));
  // With a key USGS is faster: then it is less.
  const auto time = fetch::rough_duration(all, fetch::KeyPresence::none);
  return time < std::chrono::minutes{1}
             ? downloads
             : QStringLiteral("%1, about %2")
                   .arg(downloads, comparison_words::duration(time));
}

/// The last time in `range`, whose end is not in it.
[[nodiscard]] core::Time last_of(const core::TimeRange& range) {
  return range.end() - std::chrono::milliseconds{1};
}

[[nodiscard]] QString tolerance_text(const view::PairingInputs& inputs) {
  return comparison_words::distance(QLocale{}, inputs.tolerance);
}

}  // namespace

AllStations::AllStations(const Services& services, QObject* parent)
    : QObject{parent},
      services_{services},
      job_{{.layers = services.stations.projects,
            .saved = services.saved,
            .providers = services.providers,
            .clock = services.clock,
            .timers = services.timers}} {
  QObject::connect(&job_, &AllStationsJob::changed, this,
                   &AllStations::on_news);
  QObject::connect(&job_, &AllStationsJob::runningChanged, this,
                   &AllStations::tell);
  QObject::connect(&services_.pairs, &RunPairs::changed, this,
                   &AllStations::on_inputs);
  QObject::connect(&services_.query, &Query::datumPicked, this, [this] {
    if (active_) {
      plan();
    }
  });
  QObject::connect(&services_.display, &DisplaySetting::changed, this,
                   &AllStations::on_display);
  const ProjectLayerListModel& layers = services_.stations.projects;
  QObject::connect(&layers, &ProjectLayerListModel::removed, this,
                   [this](view::LayerId layer) {
                     if (layer == run_) {
                       forget();
                     }
                   });
  QObject::connect(&layers, &ProjectLayerListModel::replaced, this,
                   &AllStations::forget);
  QObject::connect(&layers, &ProjectLayerListModel::layersChanged, this,
                   &AllStations::on_name);
  // Another session, whose answers go first.
  QObject::connect(&services_.saved, &SavedAnswers::replaced, this,
                   &AllStations::forget);
}

AllStations::~AllStations() = default;

// ---- The dialog -------------------------------------------------------------

void AllStations::open(const LayerKey& run) {
  if (not run.id()) {
    return;
  }
  const ProjectLayer* const layer = services_.stations.projects.find(*run.id());
  const StationLayer* const stations =
      layer != nullptr ? stations_of(*layer) : nullptr;
  if (stations == nullptr or stations->set().role != view::LayerRole::model) {
    return;
  }
  if (run_ != run.id()) {
    run_ = run.id();
    from_ = {};
    to_ = {};
    job_.withdraw();
    show_all();
  }
  plan();
  set_active(true);
}

void AllStations::close() {
  anew_ = false;
  job_.cancel();
  set_active(false);
}

void AllStations::set_active(bool active) {
  if (std::exchange(active_, active) != active) {
    Q_EMIT activeChanged();
  }
}

void AllStations::forget() {
  run_.reset();
  plan_again_ = false;
  anew_ = false;
  job_.forget();
  show_all();
  tell();
  set_active(false);
}

void AllStations::start() {
  if (not canStart()) {
    return;
  }
  if (scope() == AllStationsJob::Scope::due) {
    job_.start(AllStationsJob::Scope::due);
  } else {
    // The pairs too: a gauge that had no data can have some by now.
    anew_ = true;
    plan();
  }
}

void AllStations::cancel() { job_.cancel(); }

// ---- The plan ---------------------------------------------------------------

QFuture<AllStations::Planned> AllStations::plan_on_pool(
    AllStationsAsked asked, std::unique_ptr<AllStationsPlan> same_pairs) {
  return providers::run_guarded(
      *QThreadPool::globalInstance(),
      [asked = std::move(asked),
       same = std::move(same_pairs)]() mutable -> Planned {
        auto plan =
            same != nullptr
                ? std::optional{over_another_time(*std::move(same), asked)}
                : all_stations_plan(asked);
        return plan ? std::make_unique<AllStationsPlan>(*std::move(plan))
                    : nullptr;
      },
      [](fetch::Thrown thrown) noexcept -> Planned {
        return std::unexpected{thrown};
      });
}

AllStationsAsked AllStations::asked_now(view::LayerId run) const {
  AllStationsAsked next{.inputs = services_.pairs.inputs(),
                        .run = run,
                        .time = time(),
                        .picked = services_.query.picked_datum(),
                        .now = services_.clock.now()};
  if (anew_) {
    next.inputs.without.clear();
  } else if (const AllStationsAsked* const shown = job_.asked()) {
    next.inputs.without = shown->inputs.without;
  }
  return next;
}

void AllStations::on_inputs() {
  // While a plan is made nobody knows what it will be of.
  if (active_ and run_ and
      (planning_ or job_.asked() == nullptr or
       asked_now(*run_).inputs != job_.asked()->inputs)) {
    plan();
  }
}

void AllStations::plan() {
  if (not run_) {
    return;
  }
  job_.hold();
  plan_again_ = planning_;
  if (planning_) {
    tell();
    return;
  }
  planning_ = true;
  AllStationsAsked asked = asked_now(*run_);
  const AllStationsAsked* const shown = job_.asked();
  const bool same_pairs = shown != nullptr and shown->picked == asked.picked and
                          shown->inputs == asked.inputs;
  auto known =
      same_pairs ? std::make_unique<AllStationsPlan>(*job_.plan()) : nullptr;
  plan_on_pool(asked, std::move(known))
      .then(this,
            [this, asked = std::move(asked)](QFuture<Planned> made) mutable {
              planning_ = false;
              Planned planned = providers::take_finished(made);
              if (std::exchange(plan_again_, false)) {
                plan();
              } else if (run_) {
                on_planned(std::move(asked), std::move(planned));
              }
            });
  tell();
}

void AllStations::on_planned(AllStationsAsked asked, Planned planned) {
  const bool anew = std::exchange(anew_, false);
  if (not planned) {  // the memory ran out
    job_.go_on();
    tell();
    return;
  }
  if (*planned == nullptr) {
    forget();
    return;
  }
  if (job_.show(std::move(asked), *std::move(*planned))) {
    show_all();
  }
  word_times();
  check_times();
  if (anew) {
    job_.start(AllStationsJob::Scope::anew);
  }
  tell();
}

// ---- The time to compare ----------------------------------------------------

std::optional<core::Time> AllStations::own_time(const Bound& bound) const {
  const AllStationsPlan* const plan = job_.plan();
  return plan == nullptr
             ? std::nullopt
             : plan->covers.transform([&](const core::TimeRange& covers) {
                 return &bound == &from_ ? covers.begin() : last_of(covers);
               });
}

void AllStations::setFromText(const QString& text) { type(from_, text); }
void AllStations::setToText(const QString& text) { type(to_, text); }

void AllStations::type(Bound& bound, const QString& text) {
  if (text == bound.text) {
    return;
  }
  bound.text = text;
  bound.is_typed = true;
  const QTimeZone zone = services_.display.time_zone();
  const auto at = read_instant(text, zone);
  const auto run = own_time(bound);
  // The run's own time again: a field has it to the minute only.
  const bool is_own =
      at and run and *at == read_instant(instant_text(*run, zone), zone);
  bound.own = at and not is_own ? std::optional{*at} : std::nullopt;
  check_times();
  if (has_problem()) {
    tell();
  } else {
    plan();
  }
}

void AllStations::check_times() {
  const QTimeZone zone = services_.display.time_zone();
  const auto unread = [&zone](const Bound& bound) {
    const auto at = read_instant(bound.text, zone);
    return at or bound.text.isEmpty() ? QString{} : problem_text(at.error());
  };
  from_.problem = unread(from_);
  to_.problem = unread(to_);
  const auto first = from_.own.or_else([this] { return own_time(from_); });
  const auto last = to_.own.or_else([this] { return own_time(to_); });
  if (has_problem() or not first or not last) {
    return;
  }
  const auto begins = own_time(from_);
  const auto ends = own_time(to_);
  if (begins and *last < *begins) {
    to_.problem =
        QStringLiteral("The run begins %1").arg(instant_text(*begins, zone));
  } else if (ends and *first > *ends) {
    from_.problem =
        QStringLiteral("The run ends %1").arg(instant_text(*ends, zone));
  } else if (*first >= *last) {
    (from_.own ? from_ : to_).problem =
        QStringLiteral("The start is not before the end");
  }
}

bool AllStations::has_problem() const {
  return not from_.problem.isEmpty() or not to_.problem.isEmpty();
}

void AllStations::word_times() {
  const QTimeZone zone = services_.display.time_zone();
  const auto word = [&](Bound& bound) {
    const auto at = bound.own.or_else([&] { return own_time(bound); });
    if (at and not bound.is_typed) {
      bound.text = instant_text(*at, zone);
    }
  };
  word(from_);
  word(to_);
}

QVariant AllStations::day_of(const Bound& bound) const {
  const QTimeZone zone = services_.display.time_zone();
  const auto at = read_instant(bound.text, zone);
  return at ? QVariant{static_cast<int>(
                  day_in(zone, *at).time_since_epoch().count())}
            : QVariant{};
}

QVariant AllStations::fromDay() const { return day_of(from_); }
QVariant AllStations::toDay() const { return day_of(to_); }

void AllStations::set_day(Bound& bound, int day) {
  const QTimeZone zone = services_.display.time_zone();
  const auto was = read_instant(bound.text, zone);
  // The day as its midnight in UTC reads, and the time of day as it stood.
  const QString date =
      instant_text(core::Time{std::chrono::sys_days{std::chrono::days{day}}},
                   QTimeZone::utc());
  const QString time = was ? bound.text.trimmed().section(u' ', -1) : QString{};
  type(bound, time.isEmpty() ? date : date.section(u' ', 0, -2) + u' ' + time);
}

void AllStations::setFromDay(int day) { set_day(from_, day); }
void AllStations::setToDay(int day) { set_day(to_, day); }

int AllStations::today() const {
  return static_cast<int>(
      day_in(services_.display.time_zone(), services_.clock.now())
          .time_since_epoch()
          .count());
}

// ---- What came --------------------------------------------------------------

RowContext AllStations::context(const AllStationsPlan& plan) const {
  return {.stations = services_.stations,
          .inputs = job_.asked()->inputs,
          .quantity = plan.quantity,
          .run = name_,
          .units = services_.display.units(),
          .times = {.zone = services_.display.time_zone(),
                    .now = services_.clock.now()}};
}

void AllStations::show_all() {
  static_cast<void>(job_.take_news());
  name_ = run_name();
  const AllStationsPlan* const plan = job_.plan();
  if (plan == nullptr) {
    table_.reset({});
    return;
  }
  const RowContext in = context(*plan);
  table_.reset(core::to_vector(
      std::views::iota(std::size_t{0}, plan->pairs.size()) |
      std::views::transform([&](std::size_t place) {
        return table_row(plan->pairs[place], job_.outcomes()[place], in);
      })));
}

void AllStations::show_rows(std::span<const std::size_t> places) {
  const AllStationsPlan* const plan = job_.plan();
  if (places.empty() or plan == nullptr) {
    return;
  }
  const RowContext in = context(*plan);
  table_.update(core::to_vector(
      places | std::views::transform([&](std::size_t place) {
        return AllStationsTable::Change{
            .place = place,
            .row = table_row(plan->pairs[place], job_.outcomes()[place], in)};
      })));
}

void AllStations::word_rows() {
  show_rows(core::to_vector(
      std::views::iota(std::size_t{0}, job_.outcomes().size())));
}

void AllStations::on_news() {
  show_rows(job_.take_news());
  tell();
}

void AllStations::on_display() {
  if (not run_) {
    return;
  }
  // The same times, in another zone.
  from_.is_typed = false;
  to_.is_typed = false;
  word_times();
  check_times();
  word_rows();
  tell();
}

void AllStations::on_name() {
  if (QString name = run_name(); run_ and name != name_) {
    name_ = std::move(name);
    word_rows();
    Q_EMIT changed();
  }
}

void AllStations::tell() {
  name_ = run_name();
  due_ = job_.due();
  requests_ = job_.running() ? fetch::RequestsByHost{} : job_.requests(scope());
  compared_ = static_cast<std::size_t>(std::ranges::count_if(
      job_.outcomes(), has_numbers, &StationResult::outcome));
  Q_EMIT changed();
}

void AllStations::select(int row) {
  const AllStationsPlan* const plan = job_.plan();
  const int place = table_.placeAt(row);
  if (plan != nullptr and place >= 0) {
    services_.selection.select(
        view::StationRef{plan->pairs[static_cast<std::size_t>(place)].run},
        Selection::Reveal::fly_to);
  }
}

void AllStations::takeWayOut(int row) {
  const PairRow* const at = table_.at(row);
  const auto* const why =
      at != nullptr ? std::get_if<PairRow::Why>(&at->state) : nullptr;
  if (why == nullptr) {
    return;
  }
  // Each takes its own by value: what it does makes other rows.
  std::visit(
      core::Overloaded{
          [this](StateUnits state) { Q_EMIT unitsRequested(state.layer); },
          [this](ShiftRun shift) { Q_EMIT shiftRequested(shift.layer); },
          [this](ShowOnDatum on) { services_.query.show_on(on.datum); },
          // The others are of the station that Details shows.
          [](const auto&) {}},
      why->way_out);
}

// ---- What is said -----------------------------------------------------------

QString AllStations::run_name() const {
  const ProjectLayer* const layer =
      run_ ? services_.stations.projects.find(*run_) : nullptr;
  return layer != nullptr ? layer->name : QString{};
}

QString AllStations::title() const {
  return QStringLiteral("%1 · All stations").arg(name_);
}

QString AllStations::subtitle() const {
  const AllStationsPlan* const plan = job_.plan();
  if (plan == nullptr) {
    return {};
  }
  const QLocale locale;
  // One that the user chose can stand farther away.
  const bool all_near =
      std::ranges::none_of(plan->pairs, [](const StationPair& pair) {
        return pair.gauge.by == view::PairedBy::user;
      });
  const QString having = QStringLiteral("%1 of %2 stations have a gauge")
                             .arg(locale.toString(plan->pairs.size()),
                                  locale.toString(plan->stations));
  const bool is_tide =
      std::holds_alternative<view::PredictedTide>(plan->against);
  QStringList parts{is_tide ? QStringLiteral("%1 against the predicted tide")
                                  .arg(to_qstring(plan->title))
                            : to_qstring(plan->title),
                    all_near
                        ? QStringLiteral("%1 within %2")
                              .arg(having, tolerance_text(job_.asked()->inputs))
                        : having};
  if (plan->datum) {
    parts << QStringLiteral("on %1").arg(
        to_qstring(core::to_string(*plan->datum)));
  }
  return parts.join(QStringLiteral(" · "));
}

QString AllStations::emptyText() const {
  const AllStationsPlan* const plan = job_.plan();
  if (plan == nullptr) {
    return planning_ ? QStringLiteral("Looking for gauges…") : QString{};
  }
  if (not plan->pairs.empty()) {
    return {};
  }
  return plan->lists_awaited
             ? waiting_for_lists_words()
             : QStringLiteral("No station of this run has a gauge within %1.")
                   .arg(tolerance_text(job_.asked()->inputs));
}

QString AllStations::zone() const {
  return services_.display.zoneAbbreviation();
}

QString AllStations::downloadsText() const {
  if (running() or not canStart()) {
    return {};
  }
  return downloads_words(requests_);
}

bool AllStations::canStart() const {
  const AllStationsPlan* const plan = job_.plan();
  return plan != nullptr and not planning_ and not plan->lists_awaited and
         not running() and not has_problem() and
         // Anew only what a network has.
         (hasWork() or fetch::requests_in(requests_) > 0);
}

QString AllStations::startText() const {
  if (not hasWork()) {
    return QStringLiteral("Download again");
  }
  if (due_.stations == due_.failed) {
    return QStringLiteral("Try %1 again").arg(QLocale{}.toString(due_.failed));
  }
  return compared() ? QStringLiteral("Compare again")
                    : QStringLiteral("Compare");
}

double AllStations::progress() const {
  return job_.total() == 0
             ? 0.0
             : std::min(1.0, static_cast<double>(job_.done()) /
                                 static_cast<double>(job_.total()));
}

QString AllStations::statusText() const {
  const QLocale locale;
  const AllStationsPlan* const plan = job_.plan();
  if (running()) {
    return QStringLiteral("Comparing: %1 of %2 done")
        .arg(locale.toString(job_.done()), locale.toString(job_.total()));
  }
  if (plan == nullptr or plan->pairs.empty()) {
    return {};
  }
  if (plan->lists_awaited) {
    return waiting_for_lists_words();
  }
  const bool is_new = std::ranges::all_of(
      job_.outcomes(),
      [](const StationOutcome& outcome) {
        return std::holds_alternative<ToCompare>(outcome);
      },
      &StationResult::outcome);
  if (is_new) {
    return {};
  }
  const bool other_time = std::ranges::any_of(
      std::views::zip(job_.outcomes(), plan->pairs), [this](const auto& at) {
        const auto& [result, pair] = at;
        return has_numbers(result.outcome) and
               result.within != time_compared(time(), pair.covers);
      });
  return (other_time
              ? QStringLiteral("%1 of %2 stations compared, over another time")
              : QStringLiteral("%1 of %2 stations compared"))
      .arg(locale.toString(compared_), locale.toString(plan->pairs.size()));
}

bool AllStations::finished() const {
  return not running() and compared_ > 0 and
         std::ranges::none_of(
             job_.outcomes(),
             [](const StationOutcome& outcome) {
               return std::holds_alternative<ToCompare>(outcome);
             },
             &StationResult::outcome);
}

// ---- The file ---------------------------------------------------------------

bool AllStations::canExport() const { return not running() and compared_ > 0; }

QUrl AllStations::proposeStatistics() {
  const AllStationsPlan* const plan = job_.plan();
  if (plan == nullptr or not canExport() or not services_.saver.idle()) {
    return {};
  }
  const std::string name = name_.toStdString();
  const RowContext in = context(*plan);
  return services_.saver.propose(
      {.file_name = view::layer_file_name("statistics",
                                          {.name = name, .file = {}}, "csv"),
       .content = TextWriter{
           [rows = core::to_vector(
                table_.order() | std::views::transform([&](std::size_t place) {
                  return file_row(plan->pairs[place], job_.outcomes()[place],
                                  in);
                }))](std::ostream& out, const core::StopToken& stop) {
             return io::write_skill_csv(out, rows, stop);
           }}});
}

}  // namespace mov::app

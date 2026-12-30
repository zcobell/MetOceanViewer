// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/details.hpp"

#include <QFuture>
#include <QLocale>
#include <QString>
#include <QTimeZone>
#include <QtCore/QtGlobal>
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <expected>
#include <iterator>
#include <memory>
#include <optional>
#include <span>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#include "mov/app/chart.hpp"
#include "mov/app/chart_content.hpp"
#include "mov/app/data_state.hpp"
#include "mov/app/details_chart.hpp"
#include "mov/app/details_words.hpp"
#include "mov/app/display_task.hpp"
#include "mov/app/displayed.hpp"
#include "mov/app/layer_color.hpp"
#include "mov/app/message.hpp"
#include "mov/app/model_comparison.hpp"
#include "mov/app/pair_fetch.hpp"
#include "mov/app/place_words.hpp"
#include "mov/app/position_text.hpp"
#include "mov/app/saved_answers.hpp"
#include "mov/app/station_facts.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/core/station.hpp"
#include "mov/providers/take_finished.hpp"
#include "mov/view/coops_menus.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/pairing.hpp"
#include "mov/view/query_state.hpp"
#include "mov/view/series_display.hpp"

namespace mov::app {

namespace {

/// How long ago data arrived, which is `age`: "Updated 3 min ago".
[[nodiscard]] QString age_text(std::chrono::milliseconds age) {
  using namespace std::chrono;
  if (age < 1min) {
    return QStringLiteral("Updated just now");
  }
  if (age < 1h) {
    return QStringLiteral("Updated %1 min ago")
        .arg(duration_cast<minutes>(age).count());
  }
  if (age < days{1}) {
    return QStringLiteral("Updated %1 h ago")
        .arg(duration_cast<hours>(age).count());
  }
  return QStringLiteral("Updated %1 days ago")
      .arg(duration_cast<days>(age).count());
}

/// Any end without data as a state, for its message.
[[nodiscard]] DetailsState as_state(const auto& why) {
  return std::visit([](const auto& state) { return DetailsState{state}; }, why);
}

/// "Updated 3 min ago" within a sentence.
[[nodiscard]] QString uncapitalized(const QString& text) {
  return text.left(1).toLower() + text.sliced(1);
}

[[nodiscard]] ChartSubject subject_of(const Ready& ready) {
  return chart_subject(ready.arrival, ready.shown->series());
}

}  // namespace

Details::Details(DetailsSubject subject, SelectionFetch& fetch,
                 StationSources sources, const Clock& clock,
                 TimerSource& timers, TimerSource& chart_timers)
    : selection_{&subject.selection},
      query_{&subject.query},
      display_{&subject.display},
      fetch_{&fetch},
      comparison_{&subject.comparison},
      sources_{sources},
      clock_{&clock},
      chart_{clock, chart_timers},
      series_{chart_},
      age_timer_{timers.make_timer([this] {
        Q_EMIT fetchAgeChanged();
        age_timer_->start(age_refresh);
      })} {
  QObject::connect(fetch_, &SelectionFetch::started, this,
                   &Details::on_started);
  QObject::connect(fetch_, &SelectionFetch::progressed, this,
                   &Details::on_progressed);
  QObject::connect(fetch_, &SelectionFetch::outcome, this,
                   &Details::on_outcome);
  QObject::connect(query_, &Query::displayChanged, this,
                   &Details::on_display_changed);
  QObject::connect(display_, &DisplaySetting::changed, this,
                   &Details::on_display_changed);
  QObject::connect(selection_, &Selection::changed, this,
                   &Details::on_selection_changed);
  QObject::connect(&sources_.catalogs, &StationLayers::installed, this,
                   &Details::headerChanged);
  QObject::connect(&sources_.projects, &ProjectLayerListModel::layersChanged,
                   this, &Details::on_layers_changed);
  QObject::connect(&sources_.projects, &ProjectLayerListModel::settingsChanged,
                   this, &Details::on_layer_settings);
  QObject::connect(&sources_.projects, &ProjectLayerListModel::lineStyleChanged,
                   this, &Details::recompose);
  QObject::connect(comparison_, &ModelComparison::linesChanged, this,
                   &Details::on_lines_changed);
  QObject::connect(comparison_, &ModelComparison::stateChanged, this,
                   &Details::on_comparison_changed);
  if (sources_.answers != nullptr) {
    QObject::connect(sources_.answers, &SavedAnswers::replaced, this,
                     &Details::headerChanged);
  }
}

Details::~Details() = default;

void Details::retry() { fetch_->ask_network(); }

void Details::refresh() {
  if (not refreshNote().isEmpty()) {
    return;
  }
  const Ready* const shown = ready();
  if (shown != nullptr and
      std::holds_alternative<ProjectArrival>(shown->arrival)) {
    comparison_->refresh();
  } else {
    fetch_->ask_network();
  }
}

void Details::cancel() {
  if (under_refresh() != nullptr and under_refresh()->landed) {
    end_refresh(std::nullopt);  // the fetch is over, and only its display waits
  }
  fetch_->cancel();
  comparison_->cancel();
}

// ---- Events ----

void Details::on_started(FetchGeneration generation) {
  fetching_ = generation;
  landed_ = false;
  retried_ = can_retry(state_);
  if (ready() != nullptr and fetch_->asks_again()) {
    refresh_ = Refreshing{};
    tell_refresh();
    return;
  }
  set_state(Loading{});
}

void Details::on_progressed(FetchGeneration generation,
                            const FetchProgress& progress) {
  if (generation != fetching_) {
    return;
  }
  if (auto* const refresh = std::get_if<Refreshing>(&refresh_)) {
    refresh->progress = progress;
    tell_refresh();
  } else if (std::holds_alternative<Loading>(state_)) {
    set_state(Loading{.progress = progress});
  }
}

void Details::on_outcome(FetchGeneration /*generation*/,
                         const SelectionOutcome& outcome) {
  fetching_.reset();  // its progress is over
  std::visit(
      core::Overloaded{
          [this](const Idle&) { set_state(Empty{}); },
          [this](const InMemory& memory) { show_project(memory.station); },
          [this](const Fetched& fetched) {
            const auto station = selection_->station();
            const auto& sent = fetch_->sent();  // what these series answer
            const auto requested = core::range_at(
                query_->request().range, sent ? sent->now : clock_->now());
            // SelectionFetch fetches a selection, over a range that fits.
            if (not station or not requested) {
              set_state(Empty{});
              return;
            }
            landed_ = true;
            if (auto* const refresh = std::get_if<Refreshing>(&refresh_)) {
              refresh->landed = true;
            }
            display(FetchedArrival{.raw = fetched.shared(),
                                   .station = *station,
                                   .asked = query_->request().range,
                                   .request = query_->request(),
                                   .requested = *requested,
                                   .fetched = fetched.arrived()},
                    std::nullopt);
          },
          [this](const Cancelled&) { on_cancelled(); },
          [this](const Restored& restored) { on_restored(restored); },
          [this](const auto& ended) { end_without_data(ended); }},
      outcome);
}

void Details::end_without_data(DetailsState state) {
  // By the question and not by a refresh under way: that may be of another one,
  // and an outcome that sent nothing has not started any.
  if (ready() == nullptr or not fetch_->asks_again()) {
    set_state(std::move(state));
    return;
  }
  end_refresh(std::visit(
      []<class S>(const S& ended) -> std::optional<NotRefreshed> {
        if constexpr (std::is_constructible_v<decltype(NotRefreshed::why),
                                              const S&>) {
          return NotRefreshed{.why = ended};
        } else {
          return std::nullopt;
        }
      },
      state));
}

void Details::end_refresh(std::optional<NotRefreshed> why) {
  const bool landed = under_refresh() != nullptr and under_refresh()->landed;
  if (landed) {  // its display is of no use
    ++display_generation_;
    under_way_.reset();
    drop_on_pool(std::exchange(held_, std::nullopt));
    landed_ = false;
  }
  refresh_ = std::monostate{};
  if (why) {
    refresh_ = *std::move(why);
  }
  tell_refresh();
  // A change of the units meanwhile was left to the newer data's display.
  if (const Ready* const shown = ready();
      landed and shown != nullptr and
      not is_current(shown->arrival, shown->inputs)) {
    on_display_changed();
  }
  recompose();  // lines that came while the display was under way
}

void Details::tell_refresh() {
  if (not showing_) {
    Q_EMIT stateChanged();
  }
}

void Details::on_selection_changed() {
  // The next turn's restart starts the new station's fetch, or ends it at
  // once; until then nothing of the previous station shows. Always a new
  // state, even from Loading: it drops a display of the previous
  // station under way. Its last data are forgotten first and freed last:
  // the state and the chart share them until then.
  std::optional<LastReady> gone = std::exchange(last_, std::nullopt);
  compare(std::nullopt);
  set_state(Loading{});
  drop_on_pool(std::move(gone));
  Q_EMIT headerChanged();
}

void Details::show_project(const view::ProjectStationRef& ref) {
  std::optional<ProjectSeries> series = series_of(sources_.projects, ref);
  if (not series) {
    set_state(Empty{});
    return;
  }
  landed_ = true;
  display(ProjectArrival{.raw = *std::move(series), .station = ref},
          std::nullopt);
}

void Details::on_display_changed() {
  if (under_refresh() != nullptr and under_refresh()->landed) {
    return;  // the newer data's display, which is under way, sees to it
  }
  if (const Ready* shown = ready()) {
    display(shown->arrival,
            DerivedSeries{.of = {.source = source_of(shown->arrival),
                                 .inputs = derivation_inputs(shown->inputs)},
                          .series = shown->shown->shared()});
  }
}

void Details::on_layer_settings(view::LayerId layer) {
  if (const Ready* shown = ready();
      shown != nullptr and is_of(shown->arrival, layer)) {
    on_display_changed();
  }
}

void Details::on_lines_changed() {
  if (comparing_) {
    return;
  }
  std::optional<Ready> ready = std::exchange(held_, std::nullopt);
  if (not ready) {
    recompose();
    return;
  }
  if (is_current(ready->arrival, ready->inputs)) {
    install(*std::move(ready));
    return;
  }
  const DerivedSeries landed{.of = {.source = source_of(ready->arrival),
                                    .inputs = derivation_inputs(ready->inputs)},
                             .series = ready->shown->shared()};
  display(std::move(ready->arrival), landed);
}

void Details::on_comparison_changed() {
  if (comparing_) {
    return;
  }
  tell_refresh();
  Q_EMIT fetchAgeChanged();
}

void Details::on_layers_changed() {
  Q_EMIT headerChanged();
  // It names a project station's layer.
  Q_EMIT fetchAgeChanged();
  recompose();  // runs' lines have their layers' names and colors
}

void Details::on_cancelled() {
  if (under_refresh() != nullptr) {
    end_refresh(std::nullopt);
    return;
  }
  // The same fetch: the request view::edited_request makes of each, at
  // one time (a Latest range resolves at it). A project station's data
  // answer any.
  const auto answers = core::Overloaded{
      [this](const FetchedArrival& last) {
        if (saved_in(last) != nullptr) {
          return false;  // SelectionFetch would have ended Restored
        }
        return view::edited_request(query_->request(), last.fetched) ==
               view::edited_request(last.request, last.fetched);
      },
      [](const ProjectArrival&) { return true; }};
  if (not last_ or not std::visit(answers, last_->ready.arrival)) {
    set_state(Cancelled{});
    return;
  }
  show_again(last_->ready);
}

void Details::on_restored(const Restored& restored) {
  const auto station = selection_->station();
  if (not station) {
    set_state(Empty{});  // unreachable: no question without a selection
    return;
  }
  if (last_ and
      source_of(last_->ready.arrival) == SeriesSource{restored.answer}) {
    if (ready() != nullptr) {
      end_refresh(std::nullopt);  // a Cancel's, or nothing to do
      return;
    }
    show_again(last_->ready);
    return;
  }
  const Arrival arrival =
      saved_arrival(restored.answer, *station, query_->request());
  landed_ = true;
  retried_ = can_retry(state_);
  // What is shown answers another question.
  const std::uint64_t next = display_generation_ + 1;
  set_state(Loading{});
  if (display_generation_ == next) {  // else a slot has moved on
    display(arrival, std::nullopt);
  }
}

void Details::show_again(Ready shown) {
  // Its own copies: install may tell of it.
  const Arrival arrival = shown.arrival;
  const DisplayInputs inputs = shown.inputs;
  ++display_generation_;
  under_way_.reset();
  install(std::move(shown));
  if (not is_current(arrival, inputs)) {
    on_display_changed();
  }
}

// ---- The state ----

bool Details::is_current(const Arrival& arrival,
                         const DisplayInputs& inputs) const {
  return inputs == inputs_now() and
         source_of(arrival) ==
             source_of(up_to_date(arrival, sources_.projects));
}

DisplayInputs Details::inputs_now() const {
  return display_inputs(display_->choice(), query_->request().station);
}

void Details::display(Arrival arrival,
                      const std::optional<DerivedSeries>& held) {
  const DisplayInputs inputs = inputs_now();
  arrival = up_to_date(std::move(arrival), sources_.projects);
  const Derivation wanted{.source = source_of(arrival),
                          .inputs = derivation_inputs(inputs)};
  std::optional<SeriesFrom> from = series_plan(wanted, held, under_way_);
  if (not from) {
    return;  // its landing sees the new zone
  }
  const auto key = ++display_generation_;
  drop_on_pool(std::exchange(held_, std::nullopt));
  under_way_ = wanted;
  comparison_->set_units(inputs.choice.units);
  if (std::holds_alternative<Derivation>(*from)) {
    ++series_derived_;
  }
  // Nothing may follow the then(): see the declaration.
  display_on_pool(*std::move(from), {.owner = station_of(arrival),
                                     .requested = requested_of(arrival),
                                     .zone = display_->time_zone(),
                                     .now = clock_->now()})
      .then(this, [this, key, arrival = std::move(arrival),
                   inputs](QFuture<DisplayResult> f) mutable {
        DisplayResult shown = providers::take_finished(f);
        if (key != display_generation_) {  // superseded
          drop_on_pool(std::pair{std::move(arrival), std::move(shown)});
          return;
        }
        under_way_.reset();
        // The units, zone, column or the layer's settings changed while it was
        // made: made again, from these series when the zone alone did.
        if (not is_current(arrival, inputs)) {
          std::optional<DerivedSeries> landed;
          if (shown) {
            landed = DerivedSeries{.of = {.source = source_of(arrival),
                                          .inputs = derivation_inputs(inputs)},
                                   .series = shown->shared()};
          }
          display(std::move(arrival), landed);
          drop_on_pool(std::pair{std::move(landed), std::move(shown)});
          return;
        }
        if (not shown) {
          Failed failed{.failure = {.error = fetch::error_of(shown.error()),
                                    .unit = std::nullopt}};
          if (under_refresh() != nullptr and under_refresh()->landed) {
            end_refresh(NotRefreshed{.why = std::move(failed)});
          } else {
            set_state(std::move(failed));
          }
          return;
        }
        Ready made{
            .shown = std::make_shared<const Displayed>(*std::move(shown)),
            .arrival = std::move(arrival),
            .inputs = inputs};
        if (comparison_->settling()) {
          held_ = std::move(made);  // linesChanged installs it
        } else {
          install(std::move(made));
        }
      });
}

void Details::set_state(DetailsState state) {
  ++display_generation_;
  under_way_.reset();
  drop_on_pool(std::exchange(held_, std::nullopt));
  if (ready() != nullptr and last_) {
    last_->left = last_chart();
  }
  state_ = std::move(state);
  if (std::holds_alternative<Empty>(state_)) {
    compare(std::nullopt);
  }
  refresh_ = std::monostate{};
  age_timer_->stop();
  show_state(ChartContent{}, Reset{});
}

std::optional<Debut> Details::debut_of(const Ready& next) {
  const bool landed = std::exchange(landed_, false);
  const bool retried = std::exchange(retried_, false);
  const bool known =
      last_ and subject_of(last_->ready) == subject_of(next) and not retried;
  return landed and not known ? chart_.new_debut() : debut_;
}

void Details::compare(std::optional<ComparisonSubject> subject) {
  comparing_ = true;
  comparison_->show(std::move(subject));
  comparing_ = false;
}

void Details::install(Ready ready) {
  drop_on_pool(std::exchange(held_, std::nullopt));
  debut_ = debut_of(ready);
  comparison_->set_units(ready.inputs.choice.units);
  compare(comparison_subject(ready.arrival, ready.shown->series()));
  const std::optional<LastChart> before = last_chart();
  ChartContent content =
      composed(ready, before ? before->content.series()
                             : std::span<const ChartSeries>{});
  const ContentPolicy policy =
      content_policy(before, subject_of(ready), content.series());
  std::optional<LastReady> replaced =
      std::exchange(last_, LastReady{.ready = ready, .left = std::nullopt});
  state_ = std::move(ready);
  if (under_refresh() != nullptr and under_refresh()->landed) {
    refresh_ = std::monostate{};
  }
  age_timer_->start(age_refresh);
  show_state(std::move(content), policy);
  // Both hold whatever state a slot has made of it meanwhile: the chart no
  // longer shares `replaced`, and the footer's age is read anew.
  drop_on_pool(std::move(replaced));
  Q_EMIT fetchAgeChanged();
}

std::optional<view::SeriesColor> Details::compared_color(const Ready& ready) {
  const auto* const project = std::get_if<ProjectArrival>(&ready.arrival);
  const std::optional<ComparisonSubject> subject =
      project != nullptr and is_of_run(*project)
          ? comparison_subject(ready.arrival, ready.shown->series())
          : std::nullopt;
  return subject.and_then([&](const ComparisonSubject& compared) {
    const auto& series = ready.shown->series().series;
    const auto found = std::ranges::find(series, compared.quantity,
                                         [](const view::ShownSeries& s) {
                                           return s.series().meta().quantity();
                                         });
    return found != series.end() ? std::optional{found->color()} : std::nullopt;
  });
}

ChartContent Details::composed(const Ready& ready,
                               std::span<const ChartSeries> before) {
  const ChartContent own = ready.shown->chart().with_debut(debut_).with_line(
      sources_.projects.line_style(station_of(ready.arrival)));
  std::vector<ChartSeries> series{own.series().begin(), own.series().end()};
  // The color that a run's compared series has no use for.
  const std::optional<view::SeriesColor> free = compared_color(ready);
  if (const auto* const run = std::get_if<ProjectArrival>(&ready.arrival);
      run != nullptr and free) {
    const ProjectLayer* const layer =
        sources_.projects.find(run->station.layer);
    const auto compared =
        std::ranges::find(series, ChartColor{*free}, &ChartSeries::color);
    if (layer != nullptr and compared != series.end()) {
      *compared = as_run_line(std::move(*compared), *layer);
    }
  }
  // While they settle some would be in other units; linesChanged comes then.
  std::vector<ChartSeries> lines = comparison_->settling()
                                       ? std::vector<ChartSeries>{}
                                       : comparison_->lines();
  std::erase_if(lines, [&own](const ChartSeries& line) {
    return not own.span() or not view::peak_of(*line.series, own.span());
  });
  // Those that come with the station's own data are drawn in with them.
  const bool own_was_there =
      not before.empty() and before.front().debut == debut_;
  std::optional<Debut> late;
  std::ranges::for_each(lines, [&](ChartSeries& line) {
    const auto was = std::ranges::find_if(
        before, [&line](const ChartSeries& b) { return same_series(b, line); });
    if (not own_was_there) {
      line.debut = debut_;
    } else if (was != before.end()) {
      line.debut = was->debut;
    } else {
      late = late.or_else([this] { return std::optional{chart_.new_debut()}; });
      line.debut = late;
    }
    if (free and line.series->role() == view::SeriesRole::other) {
      line.color = *free;
    }
  });
  series.insert(series.end(), std::make_move_iterator(lines.begin()),
                std::make_move_iterator(lines.end()));
  // It covers the same span.
  return ChartContent::make({.series = std::move(series),
                             .zone = own.zone(),
                             .span = own.span()})
      .value();
}

void Details::recompose() {
  const Ready* const shown = ready();
  if (shown == nullptr or under_way_ or held_ or comparison_->settling()) {
    return;
  }
  const std::span<const ChartSeries> before = chart_.content().series();
  ChartContent content = composed(*shown, before);
  if (look_alike(content.series(), before)) {
    return;
  }
  stats_.recolor(recolored(*shown));
  std::optional<ChartState> state = chart_.state();
  if (state) {
    state->visible = kept_visibility(content.series(), before, state->visible);
  }
  chart_.set_content(
      std::move(content),
      state ? ContentPolicy{Restore{.state = *std::move(state)}} : Reset{});
}

std::optional<Recolored> Details::recolored(const Ready& ready) const {
  const LayerColor layer =
      facts_of(sources_, station_of(ready.arrival)).layer_color();
  return compared_color(ready).and_then(
      [&layer](view::SeriesColor own) -> std::optional<Recolored> {
        return layer.color()
                   ? std::optional{Recolored{.from = own, .to = *layer.color()}}
                   : std::nullopt;
      });
}

void Details::show_state(ChartContent content, const ContentPolicy& policy) {
  const std::uint64_t turn = ++shows_;
  const Ready* const now = ready();
  // Held: a slot may replace the state.
  std::shared_ptr<const Displayed> shown =
      now != nullptr ? now->shown : nullptr;
  const std::optional<Recolored> tiles =
      now != nullptr ? recolored(*now) : std::nullopt;
  showing_ = true;
  // An empty chart stays as it is through a fetch's progress.
  if (shown != nullptr or not chart_.content().series().empty()) {
    chart_.set_content(std::move(content), policy);
  }
  if (turn != shows_) {
    drop_on_pool(std::move(shown));  // perhaps its last owner
    return;
  }
  stats_.set(shown, tiles);
  if (turn != shows_) {
    drop_on_pool(std::move(shown));  // perhaps its last owner
    return;
  }
  showing_ = false;
  Q_EMIT stateChanged();
}

std::optional<LastChart> Details::last_chart() const {
  if (not last_ or ready() == nullptr) {
    return last_.and_then(&LastReady::left);
  }
  return chart_.state().transform([this](ChartState state) {
    return LastChart{.subject = subject_of(last_->ready),
                     .content = chart_.content(),
                     .state = std::move(state)};
  });
}

// ---- The projection ----

Details::Kind Details::kind() const {
  return std::visit(
      core::Overloaded{[](const Empty&) { return Kind::Empty; },
                       [](const Unlisted&) { return Kind::Unlisted; },
                       [](const NotOffered&) { return Kind::NotOffered; },
                       [](const Loading&) { return Kind::Loading; },
                       [](const Ready&) { return Kind::Ready; },
                       [](const Failed&) { return Kind::Failed; },
                       [](const Stalled&) { return Kind::Stalled; },
                       [](const Cancelled&) { return Kind::Cancelled; }},
      state_);
}

QString Details::loadingTitle() const {
  const StationFacts facts = header();
  if (facts.from_project()) {
    return QStringLiteral("Reading %1").arg(facts.label);
  }
  return facts.label.isEmpty()
             ? QStringLiteral("Fetching data")
             : QStringLiteral("Fetching data from %1").arg(facts.label);
}

namespace {

/// The step's request counts, when they are known (a total above 0).
std::optional<fetch::Units> known_units(
    const std::optional<FetchProgress>& progress) {
  return progress and progress->units and progress->units->total > 0
             ? progress->units
             : std::nullopt;
}

}  // namespace

std::optional<FetchProgress> Details::progress() const {
  return own_progress().or_else([this] { return gauge_progress(); });
}

std::optional<FetchProgress> Details::gauge_progress() const {
  return ready() != nullptr ? comparison_->progress() : std::nullopt;
}

const PairHere* Details::gauge() const {
  return ready() != nullptr ? std::get_if<PairHere>(&comparison_->pair())
                            : nullptr;
}

std::optional<FetchProgress> Details::own_progress() const {
  if (const Refreshing* const refresh = under_refresh()) {
    return refresh->progress;
  }
  const auto* const loading = std::get_if<Loading>(&state_);
  return loading != nullptr ? std::optional{loading->progress} : std::nullopt;
}

bool Details::progressKnown() const {
  return known_units(progress()).has_value();
}

double Details::progressFraction() const {
  const std::optional<FetchProgress> now = progress();
  const std::optional<fetch::Units> units = known_units(now);
  if (not now or not units) {
    return 0.0;
  }
  const FetchStep step = now->step;
  const double count = std::max(1, int{step.count});
  const double step_done =
      static_cast<double>(units->done) / static_cast<double>(units->total);
  return std::clamp((step.number - 1 + step_done) / count, 0.0, 1.0);
}

QString Details::progressText() const {
  return progress().transform(&progress_words).value_or(QString{});
}

QString Details::refreshingText() const {
  const bool first =
      gauge_progress() and gauge() == nullptr and under_refresh() == nullptr;
  return (first ? QStringLiteral("Fetching · %1")
                : QStringLiteral("Refreshing · %1"))
      .arg(progressText());
}

bool Details::refreshing() const {
  return under_refresh() != nullptr or gauge_progress().has_value();
}

QString Details::refreshNote() const {
  if (progress()) {
    return data_on_their_way();
  }
  const Ready* const shown = ready();
  if (shown == nullptr) {
    return canRetry() ? QString{} : QStringLiteral("No data are shown");
  }
  return std::holds_alternative<ProjectArrival>(shown->arrival) and
                 not comparison_->can_refresh()
             ? data_from_a_file()
             : QString{};
}

QString Details::notRefreshed() const {
  const auto said = [](const std::optional<Message>& why) {
    return not_refreshed_words(why ? why->title : QString{});
  };
  if (const auto* const ended = std::get_if<NotRefreshed>(&refresh_)) {
    return said(message_of(as_state(ended->why), sourceName(),
                           view::published(query_->request().station)));
  }
  const PairHere* const pair = gauge();
  const auto* const in_vain =
      pair != nullptr ? std::get_if<Unanswered>(&pair->newer) : nullptr;
  return in_vain != nullptr
             ? said(message_of(as_state(*in_vain),
                               facts_of(sources_, pair->arrival.station).label,
                               view::published(pair->arrival.request.station)))
             : QString{};
}

std::optional<Message> Details::message() const {
  return message_of(state_, sourceName(),
                    view::published(query_->request().station));
}

std::optional<Message> Details::message_of(const DetailsState& state,
                                           const QString& provider,
                                           view::Published published) {
  return std::visit(
      core::Overloaded{
          [](const Empty&) -> std::optional<Message> {
            return Message{
                .title = QStringLiteral("Nothing to fetch"),
                .body = QStringLiteral("This station's data are not fetched."),
                .details = {}};
          },
          [](const Unlisted& u) -> std::optional<Message> {
            return unlisted_words(u.station.reason);
          },
          [&provider](const NotOffered& n) -> std::optional<Message> {
            return not_offered_words(n.problem, provider);
          },
          [&](const Failed& f) -> std::optional<Message> {
            return failure_words(f.failure, provider, published);
          },
          [&provider](const Stalled&) -> std::optional<Message> {
            return stalled_words(provider);
          },
          [](const Cancelled&) -> std::optional<Message> {
            return Message{.title = QStringLiteral("Download stopped."),
                           .body = QStringLiteral("Retry to fetch the data."),
                           .details = {}};
          },
          [](const auto&) -> std::optional<Message> { return std::nullopt; }},
      state);
}

QString Details::messageTitle() const {
  const auto m = message();
  return m ? m->title : QString{};
}

QString Details::messageBody() const {
  const auto m = message();
  return m ? m->body : QString{};
}

QString Details::messageDetails() const {
  const auto m = message();
  return m ? m->details : QString{};
}

bool Details::canRetry() const { return can_retry(state_); }

Severity::Level Details::severity() const {
  if (const auto* const ended = std::get_if<NotRefreshed>(&refresh_)) {
    return severity_of(ended->why);
  }
  const PairHere* const pair = gauge();
  const auto* const in_vain =
      pair != nullptr ? std::get_if<Unanswered>(&pair->newer) : nullptr;
  return in_vain != nullptr ? severity_of(*in_vain) : severity_of(state_);
}

StationFacts Details::header() const {
  const auto current = selection_->station();
  if (not current) {
    return {};
  }
  return facts_of(sources_, *current);
}

QString Details::sourceName() const { return header().label; }
QString Details::sourceToken() const { return header().token; }
LayerColor Details::sourceColor() const { return header().layer_color(); }
QString Details::stationType() const { return header().type; }
QString Details::stationName() const { return header().name; }
QString Details::stationId() const { return header().id; }
QString Details::position() const {
  const std::optional<core::Location> at = header().at;
  return at ? place_words::position(*at) : QString{};
}

QString Details::seriesTitle() const {
  const Ready* shown = ready();
  return shown ? shown->shown->text().title : QString{};
}

QString Details::unitLine() const {
  const Ready* shown = ready();
  return shown ? shown->shown->text().unit_line : QString{};
}

QString Details::summary() const {
  const Ready* shown = ready();
  return shown ? shown->shown->text().summary : QString{};
}

QString Details::observedNote() const {
  const Ready* shown = ready();
  const auto* const arrival =
      shown != nullptr ? std::get_if<FetchedArrival>(&shown->arrival) : nullptr;
  if (arrival == nullptr or view::published(arrival->request.station) !=
                                view::Published::once_verified) {
    return {};
  }
  const bool observed = std::ranges::contains(shown->shown->series().series,
                                              view::SeriesRole::observed,
                                              &view::ShownSeries::role);
  // A range wholly after its fetch has none to publish.
  const auto range = core::range_at(arrival->request.range, arrival->fetched);
  const bool past = range and range->begin() < arrival->fetched;
  const bool predicted = std::ranges::contains(shown->shown->series().series,
                                               view::SeriesRole::predicted,
                                               &view::ShownSeries::role);
  return predicted and past and not observed ? not_yet_verified_words()
                                             : QString{};
}

QString Details::comparisonNote() const {
  if (ready() == nullptr or not comparison_->pairing()) {
    return {};
  }
  const auto of_gauge = [this](const view::Paired& paired) -> QString {
    const StationFacts facts = facts_of(sources_, paired.station);
    return std::visit(
        core::Overloaded{
            [](const NotAsked&) { return QString{}; },
            [](const PairHere&) { return QString{}; },
            [&](const Loading&) {
              return fetching_gauge_words(facts.name, facts.label);
            },
            [&](const HasNone&) { return gauge_without_words(facts.name); },
            [&](const auto& ended) {
              const auto why = message_of(DetailsState{ended}, facts.label,
                                          view::Published::at_once);
              return gauge_failed_words(facts.name,
                                        why ? why->title : QString{});
            }},
        comparison_->pair());
  };
  return std::visit(
      core::Overloaded{
          of_gauge,
          [this](const view::NoneNear&) {
            const auto without = comparison_->found_without();
            return without
                       ? gauge_without_words(facts_of(sources_, *without).name)
                       : no_gauge_near_words(comparison_->tolerance());
          },
          [](const view::Undecided&) { return waiting_for_lists_words(); },
          [](const view::PairGone& gone) { return pair_gone_words(gone.why); },
          [](const view::UnpairedByUser&) { return QString{}; }},
      *comparison_->pairing());
}

QString Details::age_of(const FetchedArrival& arrival) const {
  const core::Time now = clock_->now();
  return saved_in(arrival) != nullptr
             ? QStringLiteral("Saved %1")
                   .arg(time_text(QLocale{}, arrival.fetched,
                                  display_->time_zone(), now))
             : age_text(now - arrival.fetched);
}

QString Details::fetchAge() const {
  const Ready* shown = ready();
  if (shown == nullptr) {
    return {};
  }
  return std::visit(
      core::Overloaded{
          [this](const ProjectArrival&) {
            const QString from = QStringLiteral("From %1").arg(sourceName());
            const PairHere* const pair = gauge();
            return pair != nullptr ? from + QStringLiteral(" · gauge ") +
                                         uncapitalized(age_of(pair->arrival))
                                   : from;
          },
          [this](const FetchedArrival& arrival) { return age_of(arrival); }},
      shown->arrival);
}

}  // namespace mov::app

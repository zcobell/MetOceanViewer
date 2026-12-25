// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/details.hpp"

#include <QFuture>
#include <QString>
#include <QThreadPool>
#include <QTimeZone>
#include <QtCore/QtGlobal>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <expected>
#include <memory>
#include <optional>
#include <utility>
#include <variant>

#include "mov/app/chart.hpp"
#include "mov/app/chart_content.hpp"
#include "mov/app/details_chart.hpp"
#include "mov/app/details_words.hpp"
#include "mov/app/displayed.hpp"
#include "mov/app/message.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/core/station.hpp"
#include "mov/fetch/thrown.hpp"
#include "mov/providers/guarded.hpp"
#include "mov/providers/take_finished.hpp"
#include "mov/view/coops_menus.hpp"
#include "mov/view/series_display.hpp"

namespace mov::app {

namespace {

/// "30.404° N, 87.211° W".
[[nodiscard]] QString position_text(const core::Location& at) {
  return QStringLiteral("%1° %2, %3° %4")
      .arg(std::abs(at.lat()), 0, 'f', 3)
      .arg(at.lat() < 0 ? QLatin1Char('S') : QLatin1Char('N'))
      .arg(std::abs(at.lon()), 0, 'f', 3)
      .arg(at.lon() < 0 ? QLatin1Char('W') : QLatin1Char('E'));
}

[[nodiscard]] ChartSubject subject_of(const Ready& ready) {
  return chart_subject(ready.arrival.station, ready.arrival.request,
                       ready.shown->series());
}

/// Drops `old`, usually the last owner of a display, on the pool: freeing a
/// year of minutes takes up to 4.5 ms (docs/chart-design.md §5.1). Call it once
/// nothing on this thread still shares what `old` holds.
template <class T>
void drop_on_pool(T old) {
  QThreadPool::globalInstance()->start(
      [old = std::move(old)]() mutable { const T gone = std::move(old); });
}

}  // namespace

Details::Details(DetailsSubject subject, SelectionFetch& fetch,
                 StationSources sources, const Clock& clock,
                 TimerSource& timers, TimerSource& chart_timers)
    : selection_{&subject.selection},
      query_{&subject.query},
      display_{&subject.display},
      fetch_{&fetch},
      layers_{&sources.catalogs},
      projects_{&sources.projects},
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
  QObject::connect(layers_, &StationLayers::installed, this,
                   &Details::headerChanged);
  QObject::connect(projects_, &ProjectLayerListModel::layersChanged, this,
                   &Details::headerChanged);
}

Details::~Details() = default;

void Details::retry() { fetch_->retry(); }

void Details::cancel() { fetch_->cancel(); }

// ---- Events ----

void Details::on_started(FetchGeneration generation) {
  fetching_ = generation;
  set_state(Loading{.step = {}, .progress = std::nullopt});
}

void Details::on_progressed(FetchGeneration generation, FetchStep step,
                            fetch::Progress progress) {
  if (generation != fetching_ or not std::holds_alternative<Loading>(state_)) {
    return;
  }
  set_state(Loading{.step = step, .progress = progress});
}

void Details::on_outcome(FetchGeneration /*generation*/,
                         const FetchOutcome& outcome) {
  fetching_.reset();  // its progress is over
  std::visit(
      core::Overloaded{
          [this](const Idle&) { set_state(Empty{}); },
          [this](const InMemory& memory) { show_project(memory.station); },
          [this](const Fetched& fetched) {
            const auto& station = selection_->current();
            if (not station) {  // SelectionFetch fetches a selection
              set_state(Empty{});
              return;
            }
            const auto& sent = fetch_->sent();  // what these series answer
            const auto requested = core::range_at(
                query_->request().range, sent ? sent->now : clock_->now());
            display({.raw = SeriesSource{fetched.shared()},
                     .station = *station,
                     .request = query_->request(),
                     .requested =
                         requested ? std::optional{*requested} : std::nullopt,
                     .fetched = clock_->now()},
                    std::nullopt);
          },
          [this](const Cancelled&) { on_cancelled(); },
          [this](const auto& shown_as_is) { set_state(shown_as_is); }},
      outcome);
}

void Details::on_selection_changed() {
  // The next turn's restart starts the new station's fetch, or ends it at
  // once; until then nothing of the previous station shows. Always a new
  // state, even from Loading: it drops a display of the previous
  // station under way. Its last data are forgotten first and freed last:
  // the state and the chart share them until then.
  std::optional<LastReady> gone = std::exchange(last_, std::nullopt);
  set_state(Loading{.step = {}, .progress = std::nullopt});
  drop_on_pool(std::move(gone));
  Q_EMIT headerChanged();
}

void Details::show_project(const view::ProjectStationRef& ref) {
  const ProjectLayer* const layer = projects_->find(ref.layer);
  if (layer == nullptr) {
    set_state(Empty{});
    return;
  }
  display({.raw = ProjectSeries{.layer = layer->data, .station = ref.station},
           .station = ref,
           .request = query_->request(),
           .requested = std::nullopt,
           .fetched = clock_->now()},
          std::nullopt);
}

void Details::on_display_changed() {
  if (const Ready* shown = ready()) {
    display(shown->arrival,
            DerivedSeries{.of = {.source = shown->arrival.raw,
                                 .inputs = derivation_inputs(shown->inputs)},
                          .series = shown->shown->shared()});
  }
}

void Details::on_cancelled() {
  // The same fetch: the request view::edited_request makes of each, at
  // one time (a Latest range resolves at it).
  const bool same =
      last_ and
      view::edited_request(query_->request(), last_->ready.arrival.fetched) ==
          view::edited_request(last_->ready.arrival.request,
                               last_->ready.arrival.fetched);
  if (not same) {
    set_state(Cancelled{});
    return;
  }
  const DisplayInputs inputs = last_->ready.inputs;
  ++display_generation_;
  under_way_.reset();
  install(last_->ready);
  if (inputs != inputs_now()) {
    on_display_changed();
  }
}

// ---- The state ----

DisplayInputs Details::inputs_now() const {
  return display_inputs(display_->choice(), query_->request().station);
}

void Details::display(Arrival arrival,
                      const std::optional<DerivedSeries>& held) {
  const DisplayInputs inputs = inputs_now();
  const Derivation wanted{.source = arrival.raw,
                          .inputs = derivation_inputs(inputs)};
  SeriesPlan plan = series_plan(wanted, held, under_way_);
  if (std::holds_alternative<AwaitSeries>(plan)) {
    return;  // its landing sees the new zone
  }
  const auto key = ++display_generation_;
  under_way_ = wanted;
  if (std::holds_alternative<DeriveSeries>(plan)) {
    ++series_derived_;
  }
  using Result = std::expected<Displayed, fetch::Thrown>;
  // Nothing may follow the then(): see the declaration.
  providers::run_guarded(
      *QThreadPool::globalInstance(),
      [wanted, plan = std::move(plan),
       context = DisplayContext{.owner = arrival.station,
                                .requested = arrival.requested,
                                .zone = display_->time_zone()}]() -> Result {
        const auto* share = std::get_if<ShareSeries>(&plan);
        return share != nullptr ? worded(share->series, context)
                                : derive_display(wanted, context);
      },
      [](fetch::Thrown thrown) noexcept -> Result {
        return std::unexpected{thrown};
      })
      .then(this, [this, key, arrival = std::move(arrival),
                   inputs](QFuture<Result> f) mutable {
        Result shown = providers::take_finished(f);
        if (key != display_generation_) {  // superseded
          drop_on_pool(std::pair{std::move(arrival), std::move(shown)});
          return;
        }
        under_way_.reset();
        // The units, zone or column changed while it was made: made again,
        // from these series when the zone alone did.
        if (inputs != inputs_now()) {
          std::optional<DerivedSeries> landed;
          if (shown) {
            landed = DerivedSeries{.of = {.source = arrival.raw,
                                          .inputs = derivation_inputs(inputs)},
                                   .series = shown->shared()};
          }
          display(std::move(arrival), landed);
          drop_on_pool(std::pair{std::move(landed), std::move(shown)});
          return;
        }
        if (not shown) {
          set_state(Failed{.failure = {.error = fetch::error_of(shown.error()),
                                       .unit = std::nullopt}});
          return;
        }
        install(
            Ready{.shown = std::make_shared<const Displayed>(*std::move(shown)),
                  .arrival = std::move(arrival),
                  .inputs = inputs});
      });
}

void Details::set_state(DetailsState state) {
  ++display_generation_;
  under_way_.reset();
  if (ready() != nullptr and last_) {
    last_->left = chart_.state();
  }
  state_ = std::move(state);
  age_timer_->stop();
  show_state(Reset{});
}

void Details::install(Ready ready) {
  const ContentPolicy policy = content_policy(last_chart(), subject_of(ready),
                                              ready.shown->chart().series());
  std::optional<LastReady> replaced =
      std::exchange(last_, LastReady{.ready = ready, .left = std::nullopt});
  state_ = std::move(ready);
  age_timer_->start(age_refresh);
  show_state(policy);
  // Both hold whatever state a slot has made of it meanwhile: the chart no
  // longer shares `replaced`, and the footer's age is read anew.
  drop_on_pool(std::move(replaced));
  Q_EMIT fetchAgeChanged();
}

void Details::show_state(const ContentPolicy& policy) {
  const std::uint64_t turn = ++shows_;
  const Ready* const now = ready();
  // Held: a slot may replace the state.
  std::shared_ptr<const Displayed> shown =
      now != nullptr ? now->shown : nullptr;
  // An empty chart stays as it is through a fetch's progress.
  if (shown != nullptr or not chart_.content().series().empty()) {
    chart_.set_content(shown != nullptr ? shown->chart() : ChartContent{},
                       policy);
  }
  if (turn != shows_) {
    drop_on_pool(std::move(shown));  // perhaps its last owner
    return;
  }
  stats_.set(shown);
  if (turn != shows_) {
    drop_on_pool(std::move(shown));  // perhaps its last owner
    return;
  }
  Q_EMIT stateChanged();
}

std::optional<LastChart> Details::last_chart() const {
  if (not last_) {
    return std::nullopt;
  }
  const std::optional<ChartState> state =
      ready() != nullptr ? chart_.state() : last_->left;
  if (not state) {
    return std::nullopt;
  }
  return LastChart{.subject = subject_of(last_->ready),
                   .content = last_->ready.shown->chart(),
                   .state = *state};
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

/// The loading step's request counts, when they are known (a total above 0).
const fetch::Progress* known_progress(const DetailsState& state) {
  const auto* loading = std::get_if<Loading>(&state);
  if (loading == nullptr or not loading->progress or
      loading->progress->total == 0) {
    return nullptr;
  }
  return &*loading->progress;
}

}  // namespace

bool Details::progressKnown() const {
  return known_progress(state_) != nullptr;
}

double Details::progressFraction() const {
  const fetch::Progress* const progress = known_progress(state_);
  if (progress == nullptr) {
    return 0.0;
  }
  const auto& loading = std::get<Loading>(state_);
  const double count = std::max(1, int{loading.step.count});
  const double step_done = static_cast<double>(progress->done) /
                           static_cast<double>(progress->total);
  return std::clamp((loading.step.number - 1 + step_done) / count, 0.0, 1.0);
}

QString Details::progressText() const {
  const auto* loading = std::get_if<Loading>(&state_);
  if (loading == nullptr) {
    return {};
  }
  QString text;
  if (loading->step.count > 1) {
    text = QStringLiteral("Step %1 of %2")
               .arg(int{loading->step.number})
               .arg(int{loading->step.count});
  }
  const fetch::Progress* const progress = known_progress(state_);
  if (progress == nullptr) {
    return text.isEmpty() ? QStringLiteral("Starting") : text;
  }
  const QString requests = QStringLiteral("%1 of %2 requests")
                               .arg(progress->done)
                               .arg(progress->total);
  return text.isEmpty() ? requests : text + QStringLiteral(" · ") + requests;
}

std::optional<Message> Details::message() const {
  const QString provider = sourceName();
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
            return failure_words(f.failure, provider,
                                 view::published(query_->request().station));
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
      state_);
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

bool Details::canRetry() const {
  return std::holds_alternative<Failed>(state_) or
         std::holds_alternative<Stalled>(state_) or
         std::holds_alternative<Cancelled>(state_);
}

StationFacts Details::header() const {
  const auto& current = selection_->current();
  if (not current) {
    return {};
  }
  return facts_of(*layers_, *projects_, *current);
}

QString Details::sourceName() const { return header().label; }
QString Details::sourceToken() const { return header().token; }
int Details::sourceSlot() const { return header().palette_index(); }
QString Details::stationType() const { return header().type; }
QString Details::stationName() const { return header().name; }
QString Details::stationId() const { return header().id; }
QString Details::position() const {
  const std::optional<core::Location> at = header().at;
  return at ? position_text(*at) : QString{};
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
  if (shown == nullptr or view::published(shown->arrival.request.station) !=
                              view::Published::once_verified) {
    return {};
  }
  const bool observed = std::ranges::contains(shown->shown->series().series,
                                              view::SeriesRole::observed,
                                              &view::ShownSeries::role);
  // A range wholly after its fetch has none to publish.
  const auto range =
      core::range_at(shown->arrival.request.range, shown->arrival.fetched);
  const bool past = range and range->begin() < shown->arrival.fetched;
  const bool predicted = std::ranges::contains(shown->shown->series().series,
                                               view::SeriesRole::predicted,
                                               &view::ShownSeries::role);
  return predicted and past and not observed ? not_yet_verified_words()
                                             : QString{};
}

QString Details::fetchAge() const {
  const Ready* shown = ready();
  if (shown == nullptr) {
    return {};
  }
  if (const auto* project = std::get_if<ProjectSeries>(&shown->arrival.raw)) {
    return QStringLiteral("From %1").arg(project->layer->name);
  }
  using namespace std::chrono;
  const auto age = clock_->now() - shown->arrival.fetched;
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

}  // namespace mov::app

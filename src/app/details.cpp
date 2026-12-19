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
#include <expected>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <utility>
#include <variant>

#include "mov/app/displayed.hpp"
#include "mov/app/message.hpp"
#include "mov/app/to_message.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/provider/station_type.hpp"
#include "mov/core/station.hpp"
#include "mov/fetch/thrown.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/providers/guarded.hpp"
#include "mov/providers/take_finished.hpp"
#include "mov/view/network_rows.hpp"

namespace mov::app {

namespace {

[[nodiscard]] QString to_qstring(std::string_view text) {
  return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

/// "30.404° N, 87.211° W".
[[nodiscard]] QString position_text(const core::Location& at) {
  return QStringLiteral("%1° %2, %3° %4")
      .arg(std::abs(at.lat()), 0, 'f', 3)
      .arg(at.lat() < 0 ? QLatin1Char('S') : QLatin1Char('N'))
      .arg(std::abs(at.lon()), 0, 'f', 3)
      .arg(at.lon() < 0 ? QLatin1Char('W') : QLatin1Char('E'));
}

/// Why a CO-OPS station has no menus, for the panel.
[[nodiscard]] Message unlisted_message(view::UnlistedReason reason) {
  switch (reason) {
    case view::UnlistedReason::no_catalog:
      return {.title = QStringLiteral("Station list loading"),
              .body = QStringLiteral("This station's data can be fetched once "
                                     "the NOAA CO-OPS station list is loaded."),
              .details = {}};
    case view::UnlistedReason::not_in_catalog:
      return {.title = QStringLiteral("Not in the station list"),
              .body = QStringLiteral("The NOAA CO-OPS station list does not "
                                     "include this station."),
              .details = {}};
    case view::UnlistedReason::offers_nothing:
      break;
  }
  return {
      .title = QStringLiteral("No data offered"),
      .body = QStringLiteral("NOAA CO-OPS offers no data for this station."),
      .details = {}};
}

}  // namespace

Details::Details(const Selection& selection, const Query& query,
                 SelectionFetch& fetch, const StationLayers& layers,
                 const Clock& clock, TimerSource& timers)
    : selection_{&selection},
      query_{&query},
      fetch_{&fetch},
      layers_{&layers},
      clock_{&clock},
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
  QObject::connect(selection_, &Selection::changed, this,
                   &Details::on_selection_changed);
  QObject::connect(layers_, &StationLayers::installed, this,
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
  std::visit(core::Overloaded{
                 [this](const Idle&) { set_state(Empty{}); },
                 [this](const Fetched& fetched) {
                   const auto& station = selection_->current();
                   if (not station) {  // SelectionFetch fetches a selection
                     set_state(Empty{});
                     return;
                   }
                   display(fetched.shared(), *station, query_->state().request,
                           clock_->now());
                 },
                 [this](const Cancelled&) { on_cancelled(); },
                 [this](const auto& shown_as_is) { set_state(shown_as_is); }},
             outcome);
}

void Details::on_selection_changed() {
  Q_EMIT headerChanged();
  // The next turn's restart starts the new station's fetch, or ends it at
  // once; until then nothing of the previous station shows. Always a new
  // state, even from Loading: it drops a display of the previous
  // station under way.
  set_state(Loading{.step = {}, .progress = std::nullopt});
}

void Details::on_display_changed() {
  if (const Ready* shown = ready()) {
    display(shown->raw, shown->station, shown->request, shown->fetched);
  }
}

void Details::on_cancelled() {
  // The same fetch: the request view::edited_request makes of each, at
  // one time (a Latest range resolves at it).
  const bool same =
      last_ready_ and selection_->current() == last_ready_->station and
      view::edited_request(query_->state().request, last_ready_->fetched) ==
          view::edited_request(last_ready_->request, last_ready_->fetched);
  if (not same) {
    set_state(Cancelled{});
    return;
  }
  const Ready again = *last_ready_;
  ++display_generation_;
  install(again);
  if (again.inputs != display_inputs(query_->state())) {
    on_display_changed();
  }
}

// ---- The state ----

void Details::display(const std::shared_ptr<const RawSeries>& raw,
                      view::StationRef station, view::RequestState request,
                      core::Time fetched) {
  const auto key = ++display_generation_;
  const DisplayInputs inputs = display_inputs(query_->state());
  using Result = std::expected<Displayed, fetch::Thrown>;
  providers::run_guarded(
      *QThreadPool::globalInstance(),
      [raw, inputs, zone = query_->display_zone()]() -> Result {
        return derive_display(*raw, inputs, zone);
      },
      [](fetch::Thrown thrown) noexcept -> Result {
        return std::unexpected{thrown};
      })
      .then(this, [this, key, raw, station = std::move(station),
                   request = std::move(request), inputs,
                   fetched](QFuture<Result> f) {
        Result shown = providers::take_finished(f);
        if (key != display_generation_) {
          return;  // superseded
        }
        // The units, zone or column changed while it was made (before
        // Ready, so on_display_changed did not start another).
        if (inputs != display_inputs(query_->state())) {
          display(raw, station, request, fetched);
          return;
        }
        if (not shown) {
          set_state(Failed{.failure = {.error = fetch::error_of(shown.error()),
                                       .unit = std::nullopt}});
          return;
        }
        install(
            Ready{.shown = std::make_shared<const Displayed>(*std::move(shown)),
                  .raw = raw,
                  .station = station,
                  .request = request,
                  .inputs = inputs,
                  .fetched = fetched});
      });
}

void Details::set_state(DetailsState state) {
  ++display_generation_;
  if (ready() != nullptr) {
    last_visible_ = series_.visibility();
  }
  state_ = std::move(state);
  age_timer_->stop();
  series_.set(nullptr);
  stats_.set(nullptr);
  Q_EMIT stateChanged();
}

void Details::install(Ready ready) {
  if (this->ready() != nullptr) {
    last_visible_ = series_.visibility();
  }
  // The same fetch keeps its rows' visibility (in other units, or shown
  // again after a Cancel).
  const bool same_fetch = last_ready_ and last_ready_->raw == ready.raw;
  series_.set(ready.shown, same_fetch ? last_visible_ : std::vector<bool>{});
  stats_.set(ready.shown);
  last_ready_ = ready;
  state_ = std::move(ready);
  age_timer_->start(age_refresh);
  Q_EMIT stateChanged();
  Q_EMIT fetchAgeChanged();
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
  const QString provider = providerName();
  return provider.isEmpty()
             ? QStringLiteral("Fetching data")
             : QStringLiteral("Fetching data from %1").arg(provider);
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
  return std::visit(
      core::Overloaded{
          [](const Empty&) -> std::optional<Message> {
            return Message{
                .title = QStringLiteral("Nothing to fetch"),
                .body = QStringLiteral("This station's data are not fetched."),
                .details = {}};
          },
          [](const Unlisted& u) -> std::optional<Message> {
            return unlisted_message(u.station.reason);
          },
          [](const NotOffered& n) -> std::optional<Message> {
            return to_message(n.problem);
          },
          [](const Failed& f) -> std::optional<Message> {
            return to_message(f.failure);
          },
          [](const Stalled&) -> std::optional<Message> {
            return Message{
                .title = QStringLiteral("The fetch stalled"),
                .body = QStringLiteral(
                    "No data arrived for two minutes, so the fetch was "
                    "stopped."),
                .details = {}};
          },
          [](const Cancelled&) -> std::optional<Message> {
            return Message{.title = QStringLiteral("Fetch cancelled"),
                           .body = QStringLiteral("The data were not fetched."),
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

Details::Header Details::header() const {
  const auto& current = selection_->current();
  if (not current) {
    return {};
  }
  return std::visit(
      core::Overloaded{
          [this]<io::CatalogProvider P>(const view::CatalogRef<P>& ref) {
            Header h{.provider_name = to_qstring(view::network_label<P>),
                     .provider_token = to_qstring(core::to_token(P::source)),
                     .type = {},
                     .name = to_qstring(ref.id.value()),
                     .id = to_qstring(ref.id.value()),
                     .position = {}};
            const SharedLayer<P>& layer = layers_->layer<P>();
            const auto* entry = layer ? layer->catalog->find(ref.id) : nullptr;
            if (entry == nullptr) {
              return h;
            }
            if (not entry->station.name.view().empty()) {
              h.name = to_qstring(entry->station.name.view());
            }
            h.position = position_text(entry->station.location);
            const core::TypeSet types = core::station_types(entry->caps);
            const std::span<const core::StationType> order =
                core::station_types_of<P>();
            const auto first = std::ranges::find_if(
                order,
                [types](core::StationType t) { return types.contains(t); });
            if (first != order.end()) {
              h.type = to_qstring(view::label(*first));
            }
            return h;
          },
          [](const view::ProjectStationRef&) { return Header{}; }},
      *current);
}

QString Details::providerName() const { return header().provider_name; }
QString Details::providerToken() const { return header().provider_token; }
QString Details::stationType() const { return header().type; }
QString Details::stationName() const { return header().name; }
QString Details::stationId() const { return header().id; }
QString Details::position() const { return header().position; }

QString Details::seriesTitle() const {
  const Ready* shown = ready();
  return shown ? shown->shown->title : QString{};
}

QString Details::unitLine() const {
  const Ready* shown = ready();
  return shown ? shown->shown->unit_line : QString{};
}

QString Details::summary() const {
  const Ready* shown = ready();
  return shown ? shown->shown->summary : QString{};
}

QString Details::fetchAge() const {
  const Ready* shown = ready();
  if (shown == nullptr) {
    return {};
  }
  using namespace std::chrono;
  const auto age = clock_->now() - shown->fetched;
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

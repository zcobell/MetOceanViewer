// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QObject>
#include <QString>
#include <QtCore/QtTypes>
#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
#include <variant>

#include "mov/app/chart.hpp"
#include "mov/app/clock.hpp"
#include "mov/app/details_chart.hpp"
#include "mov/app/display_setting.hpp"
#include "mov/app/displayed.hpp"
#include "mov/app/message.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/query.hpp"
#include "mov/app/selection.hpp"
#include "mov/app/selection_fetch.hpp"
#include "mov/app/series_list_model.hpp"
#include "mov/app/station_facts.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/app/timer.hpp"
#include "mov/core/time.hpp"
#include "mov/fetch/steps.hpp"
#include "mov/view/query_state.hpp"
#include "mov/view/station_ref.hpp"

namespace mov::app {

// ---- What the Details panel shows (docs/gui-design.md §4.7) ----
// With SelectionFetch's outcomes Unlisted, NotOffered, Failed, Stalled and
// Cancelled, which it shows as they are.

/// Nothing to show: no selection.
struct Empty {
  friend constexpr bool operator==(Empty, Empty) = default;
};

/// A fetch under way.
struct Loading {
  FetchProgress progress;
  friend constexpr bool operator==(const Loading&, const Loading&) = default;
};

/// Series as they arrived: what they are, of which station, for which
/// request, and when. Every display of them, in whatever units and zone,
/// starts from this.
///
/// A project station was asked nothing: its series are its file's, all of
/// them, and never go out of date. `requested` is nullopt for it and for no
/// other, and says so to a reader; the range in `request` and `fetched` mean
/// nothing for it.
struct Arrival {
  /// The fetch's series, or a project station's (from memory).
  SeriesSource raw;
  view::StationRef station;
  /// The request state at the outcome. Compare fetches with
  /// view::edited_request, which ignores the NDBC column.
  view::RequestState request;
  /// The instants `request`'s range was when it was sent; nullopt for a
  /// project station.
  std::optional<core::TimeRange> requested;
  /// When the series arrived.
  core::Time fetched;
};

/// An arrival, displayed: `shown` is in the display `inputs`.
struct Ready {
  std::shared_ptr<const Displayed> shown;
  Arrival arrival;
  DisplayInputs inputs;
};

using DetailsState = std::variant<Empty, Unlisted, NotOffered, Loading, Ready,
                                  Failed, Stalled, Cancelled>;

/// What Details shows: the station, what is asked of it, and the units and
/// zone. Each must outlive what holds this.
struct DetailsSubject {
  const Selection& selection;
  const Query& query;
  const DisplaySetting& display;
};

/// The Details panel (docs/gui-design.md §4.7): the selected
/// station's header, its fetch's state and, once fetched, its chart
/// (chart()), the chart's series as rows (series()), stat tiles (stats()) and
/// footer.
///
/// - Chart, rows, tiles and footer are of one Displayed and change in one
///   turn: state() first, then the chart (and with it the rows), the tiles,
///   then stateChanged (and fetchAgeChanged, for the footer's age). The chart
///   has content exactly while the state is Ready, so with the panel closed it
///   holds none and runs no timer. content_policy decides what the chart keeps
///   of the user's window and hidden series from one display to the next, a
///   fetch between them included; a change of the selection forgets them.
/// - SelectionFetch's started and progressed make the state Loading (the
///   progress of the fetch whose started came last); its outcome ends it.
/// - A Fetched outcome is displayed off the GUI thread: derive_display
///   on the global pool, from the shared raw series, with the display
///   inputs (DisplayInputs: DisplaySetting's units and zone, Query's NDBC
///   column) read when it starts.
///   The result is installed as Ready unless something changed the state
///   or the selection meanwhile (a generation, §3.4); the pool task is
///   never cancelled, a superseded one is dropped. The state stays Loading
///   until then.
/// - DisplaySetting::changed and Query::displayChanged display the Ready
///   series again in the new
///   units, zone or column, from the raw series held: nothing is fetched.
///   A display that finishes in a choice no longer current is made again.
///   The same series are never derived twice (series_plan): a new zone
///   alone words the series shown again, or those of the display under way
///   when they land.
/// - Cancelled shows the last Ready again, its chart as the user left it,
///   when it is of the selected station and the current request (the same
///   view::edited_request); otherwise the state is Cancelled.
/// - A selection change makes the state Loading at once, so a Ready of
///   the previous station is never shown under the new one's header.
/// - A project station is displayed from its layer's table in memory, on
///   the pool as a fetch is, when SelectionFetch ends its turn with
///   InMemory (it fetches nothing for one). Its footer names the file instead
///   of the fetch's age.
/// - retry() and cancel() are SelectionFetch's.
///
/// Registered for QML by ui as the uncreatable type `Details`. GUI thread.
/// Not final: QML's registration derives from it.
class Details : public QObject {
  Q_OBJECT
  Q_PROPERTY(mov::app::Details::Kind kind READ kind NOTIFY stateChanged FINAL)
  /// There is a chart to show and to expand: Ready.
  Q_PROPERTY(bool hasChart READ has_chart NOTIFY stateChanged FINAL)
  // Loading.
  Q_PROPERTY(QString loadingTitle READ loadingTitle NOTIFY headerChanged FINAL)
  /// Whether the step's progress is known (a bar, not a spinner).
  Q_PROPERTY(bool progressKnown READ progressKnown NOTIFY stateChanged FINAL)
  /// The fetch's fraction done, over its steps: 0 to 1.
  Q_PROPERTY(
      double progressFraction READ progressFraction NOTIFY stateChanged FINAL)
  /// "Step 1 of 2 · 3 of 5 requests", "Waiting for other requests"
  /// (progress_words).
  Q_PROPERTY(QString progressText READ progressText NOTIFY stateChanged FINAL)
  // Unlisted, NotOffered, Failed, Stalled, Cancelled and Empty.
  Q_PROPERTY(QString messageTitle READ messageTitle NOTIFY stateChanged FINAL)
  Q_PROPERTY(QString messageBody READ messageBody NOTIFY stateChanged FINAL)
  Q_PROPERTY(
      QString messageDetails READ messageDetails NOTIFY stateChanged FINAL)
  /// Failed, Stalled and Cancelled offer Retry (can_retry).
  Q_PROPERTY(bool canRetry READ canRetry NOTIFY stateChanged FINAL)
  /// The message's.
  Q_PROPERTY(mov::app::Details::Severity severity READ severity NOTIFY
                 stateChanged FINAL)
  // The header: the selected station.
  /// The station's source: "NOAA CO-OPS", "USGS", "NDBC", or a project
  /// station's layer name.
  Q_PROPERTY(QString sourceName READ sourceName NOTIFY headerChanged FINAL)
  /// "noaa_coops", "usgs", "ndbc" or "project" (station_facts.hpp): with
  /// sourceSlot, Tokens.sourceStyle gives the badge's color and glyph.
  Q_PROPERTY(QString sourceToken READ sourceToken NOTIFY headerChanged FINAL)
  /// A project station's palette slot; 0 for a catalog station.
  Q_PROPERTY(int sourceSlot READ sourceSlot NOTIFY headerChanged FINAL)

  /// The station's first type's label ("Water level"); empty when the
  /// catalog does not list it.
  Q_PROPERTY(QString stationType READ stationType NOTIFY headerChanged FINAL)
  /// Its name, else its id.
  Q_PROPERTY(QString stationName READ stationName NOTIFY headerChanged FINAL)
  Q_PROPERTY(QString stationId READ stationId NOTIFY headerChanged FINAL)
  /// "30.404° N, 87.211° W"; empty when the catalog does not list it.
  Q_PROPERTY(QString position READ position NOTIFY headerChanged FINAL)
  // Ready.
  /// The chart's title and unit line: "Water level", "m above MLLW".
  Q_PROPERTY(QString seriesTitle READ seriesTitle NOTIFY stateChanged FINAL)
  Q_PROPERTY(QString unitLine READ unitLine NOTIFY stateChanged FINAL)
  /// The footer's count and interval.
  Q_PROPERTY(QString summary READ summary NOTIFY stateChanged FINAL)
  /// Why predictions are shown without the observations asked for: hourly
  /// ones are published only once verified. Empty otherwise.
  Q_PROPERTY(QString observedNote READ observedNote NOTIFY stateChanged FINAL)
  /// "Updated 2 min ago", refreshed every age_refresh.
  Q_PROPERTY(QString fetchAge READ fetchAge NOTIFY fetchAgeChanged FINAL)
  /// The chart of the series. The panel draws Chart::panel, the expanded
  /// chart Chart::expanded.
  Q_PROPERTY(mov::app::Chart* chart READ chart CONSTANT FINAL)
  Q_PROPERTY(mov::app::SeriesListModel* series READ series CONSTANT FINAL)
  Q_PROPERTY(mov::app::StatListModel* stats READ stats CONSTANT FINAL)

 public:
  /// The state's alternative, for QML's StackLayout.
  enum class Kind : quint8 {
    Empty,
    Unlisted,
    NotOffered,
    Loading,
    Ready,
    Failed,
    Stalled,
    Cancelled,
  };
  Q_ENUM(Kind)

  /// How much a message about a station's data is made of, here and in the row
  /// of a compared station (severity_of).
  enum class Severity : quint8 {
    Info,     ///< nothing went wrong: a Cancel, a station that is not listed
    Warning,  ///< the provider went silent
    Failure,  ///< the fetch failed
  };
  Q_ENUM(Severity)

  /// How often fetchAge is worded again while Ready.
  static constexpr std::chrono::seconds age_refresh{30};

  /// Every argument must outlive the object. `chart_timers` are the chart's
  /// (Chart), `timers` all the others.
  Details(DetailsSubject subject, SelectionFetch& fetch, StationSources sources,
          const Clock& clock, TimerSource& timers, TimerSource& chart_timers);
  Details(const Details&) = delete;
  Details& operator=(const Details&) = delete;
  Details(Details&&) = delete;
  Details& operator=(Details&&) = delete;
  ~Details() override;

  [[nodiscard]] const DetailsState& state() const noexcept { return state_; }

  /// Fetches the selected station again (SelectionFetch::retry).
  Q_INVOKABLE void retry();
  /// Stops the fetch under way (SelectionFetch::cancel).
  Q_INVOKABLE void cancel();

  [[nodiscard]] Kind kind() const;
  [[nodiscard]] bool has_chart() const { return kind() == Kind::Ready; }
  [[nodiscard]] QString loadingTitle() const;
  [[nodiscard]] bool progressKnown() const;
  [[nodiscard]] double progressFraction() const;
  [[nodiscard]] QString progressText() const;
  [[nodiscard]] QString messageTitle() const;
  [[nodiscard]] QString messageBody() const;
  [[nodiscard]] QString messageDetails() const;
  [[nodiscard]] bool canRetry() const;
  [[nodiscard]] Severity severity() const;
  [[nodiscard]] QString sourceName() const;
  [[nodiscard]] QString sourceToken() const;
  [[nodiscard]] int sourceSlot() const;
  [[nodiscard]] QString stationType() const;
  [[nodiscard]] QString stationName() const;
  [[nodiscard]] QString stationId() const;
  [[nodiscard]] QString position() const;
  [[nodiscard]] QString seriesTitle() const;
  [[nodiscard]] QString unitLine() const;
  [[nodiscard]] QString summary() const;
  [[nodiscard]] QString observedNote() const;
  [[nodiscard]] QString fetchAge() const;
  /// How many displays derived their series rather than share them: for
  /// tests.
  [[nodiscard]] std::uint64_t series_derived() const noexcept {
    return series_derived_;
  }
  /// The selected station's chart. All its series are that station's: the
  /// export takes the first one's owner for the whole chart, and refuses a
  /// chart with several (station_snapshot, view::StationSnapshot).
  [[nodiscard]] Chart* chart() noexcept { return &chart_; }
  [[nodiscard]] SeriesListModel* series() noexcept { return &series_; }
  [[nodiscard]] StatListModel* stats() noexcept { return &stats_; }

 Q_SIGNALS:
  /// state() changed, and with it the models and the chart, which have
  /// already told of it.
  void stateChanged();
  /// The selected station, or its catalog entry, changed.
  void headerChanged();
  void fetchAgeChanged();

 private:
  /// What the header shows of the selected station (facts_of); empty
  /// without a selection.
  [[nodiscard]] StationFacts header() const;
  /// Shows the selected project station `ref` from memory, or Empty when
  /// its layer is gone.
  void show_project(const view::ProjectStationRef& ref);

  void on_started(FetchGeneration generation);
  void on_progressed(FetchGeneration generation, const FetchProgress& progress);
  void on_outcome(FetchGeneration generation, const FetchOutcome& outcome);
  void on_selection_changed();
  void on_display_changed();
  /// Shows the last Ready again, or Cancelled.
  void on_cancelled();

  /// The display inputs now.
  [[nodiscard]] DisplayInputs inputs_now() const;
  /// Displays `arrival` on the pool in the current display inputs and
  /// installs it as Ready, sharing the series `held` when they are its
  /// (series_plan). The pool may be done before the continuation is
  /// attached: then install() and its signals run inside this call, so
  /// also inside Query::displayChanged or DisplaySetting::changed.
  void display(Arrival arrival, const std::optional<DerivedSeries>& held);
  /// Any state but a display's: drops a display under way.
  void set_state(DetailsState state);
  void install(Ready ready);
  /// The debut of the data of `next`: a new one for data that have just landed
  /// and that the user has not seen (another station, parameter or range, or
  /// Retry); the last display's for the same data shown again and for a
  /// refresh. Call it before `next` is the last display.
  [[nodiscard]] std::optional<Debut> debut_of(const Ready& next);
  /// Puts state_ on the chart and the models, then emits stateChanged.
  /// Nothing may follow it that takes the state for the one put on: a slot
  /// may have changed it.
  void show_state(const ContentPolicy& policy);
  /// The last Ready and how the user left its chart; nullopt without one, or
  /// when its chart had no time to show.
  [[nodiscard]] std::optional<LastChart> last_chart() const;
  /// The message of a state that has one.
  [[nodiscard]] std::optional<Message> message() const;
  [[nodiscard]] const Ready* ready() const noexcept {
    return std::get_if<Ready>(&state_);
  }

  const Selection* selection_;
  const Query* query_;
  const DisplaySetting* display_;
  SelectionFetch* fetch_;
  const StationLayers* layers_;
  const ProjectLayerListModel* projects_;
  const Clock* clock_;
  DetailsState state_;
  /// The last Ready of the station selected, for Cancel to show again and
  /// for content_policy, and how the user had left its chart when it left the
  /// screen (while it is shown, the chart knows).
  struct LastReady {
    Ready ready;
    std::optional<ChartState> left;
  };
  std::optional<LastReady> last_;
  /// The fetch whose started came last, until its outcome.
  std::optional<FetchGeneration> fetching_;
  /// Counts displays and state changes: a display installs only if
  /// nothing came after it.
  std::uint64_t display_generation_ = 0;
  /// The derivation of the series that the current generation's display will
  /// have; none without a display under way.
  std::optional<Derivation> under_way_;
  std::uint64_t series_derived_ = 0;
  /// Counts show_state: an outer one stops when a slot of its signals has
  /// shown a later state.
  std::uint64_t shows_ = 0;
  Chart chart_;
  /// A display under way is of data that have just landed, not of those shown
  /// already.
  bool landed_ = false;
  /// The fetch under way was asked for again after it failed or was stopped.
  bool retried_ = false;
  /// Of the data on the chart, or last on it.
  std::optional<Debut> debut_;
  /// chart_'s series.
  SeriesListModel series_;
  StatListModel stats_;
  std::unique_ptr<Timer> age_timer_;
};

/// The one rule of what is a failure, for Details and the compared stations.
template <class... States>
[[nodiscard]] Details::Severity severity_of(
    const std::variant<States...>& state) {
  if (std::holds_alternative<Failed>(state)) {
    return Details::Severity::Failure;
  }
  return std::holds_alternative<Stalled>(state) ? Details::Severity::Warning
                                                : Details::Severity::Info;
}

}  // namespace mov::app

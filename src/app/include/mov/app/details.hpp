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
#include <span>
#include <variant>

#include "mov/app/chart.hpp"
#include "mov/app/clock.hpp"
#include "mov/app/data_state.hpp"
#include "mov/app/details_chart.hpp"
#include "mov/app/display_setting.hpp"
#include "mov/app/displayed.hpp"
#include "mov/app/layer_color.hpp"
#include "mov/app/message.hpp"
#include "mov/app/model_comparison.hpp"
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
#include "mov/view/layer_id.hpp"
#include "mov/view/query_state.hpp"
#include "mov/view/series_display.hpp"
#include "mov/view/station_ref.hpp"

namespace mov::app {

// ---- What the Details panel shows (docs/gui-design.md §4.7) ----
// With SelectionFetch's outcomes Unlisted, NotOffered, Failed, Stalled and
// Cancelled, which it shows as they are, and data_state.hpp's Loading and
// Ready.

/// Nothing to show: no selection.
struct Empty {
  friend constexpr bool operator==(Empty, Empty) = default;
};

using DetailsState = std::variant<Empty, Unlisted, NotOffered, Loading, Ready,
                                  Failed, Stalled, Cancelled, HeldBack>;

/// Newer data than those shown are on their way: they stay until those come.
struct Refreshing {
  FetchProgress progress;
  /// They are here, and their display is made.
  bool landed = false;
  friend constexpr bool operator==(const Refreshing&,
                                   const Refreshing&) = default;
};
/// They did not come; the ones from before are shown still.
struct NotRefreshed {
  WhyNotRefreshed why;
};

/// What Details shows: the station, what is asked of it, the units and zone,
/// and what stands beside it. Each must outlive what holds this.
struct DetailsSubject {
  const Selection& selection;
  const Query& query;
  const DisplaySetting& display;
  /// Details' alone: it compares what that tells it.
  ModelComparison& comparison;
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
/// - DisplaySetting::changed and Query::displayChanged display the Ready series
///   again in the new units, zone or column, from the raw series held: nothing
///   is fetched. A display that finishes in a choice no longer current is made
///   again. The same series are never derived twice (series_plan): a new zone
///   alone words the series shown again, or those of the display under way when
///   they land.
/// - **A refresh** (refresh(), "Fetch range", a new catalog:
///   SelectionFetch::asks_again) leaves the state Ready and the chart as it is
///   until the newer data are displayed; refreshing() and the progress say that
///   it is under way. When it fails, notRefreshed() says why, until the next
///   one or other data. Cancel ends it without a word, also when the newer data
///   have come and only their display is not ready.
/// - **The lines beside it.** The chart has the runs that stand beside a gauge,
///   or a run's gauge and the other runs there, behind the station's own series
///   (ModelComparison, which Details tells what it shows; app::composed puts
///   them together). They come when they are ready: then the chart is composed
///   again, in the window as it is, and the state stays Ready. The title, the
///   tiles and the footer's count are the selected station's, and so is what
///   Compare takes over. New units appear on all of them in one turn: whichever
///   is made first waits for the other. For a run's station refresh(), cancel()
///   and the progress are the gauge's.
/// - Cancelled shows the last Ready again, its chart as the user left it,
///   when it is of the selected station and the current request (the same
///   view::edited_request); otherwise the state is Cancelled.
/// - A Restored outcome is displayed as a Fetched one is, from the session's
///   answer (SavedAnswers); the one that was shown last is shown again as the
///   user left it.
/// - A selection change makes the state Loading at once, so a Ready of
///   the previous station is never shown under the new one's header.
/// - A project station is displayed from its layer's table in memory, on
///   the pool as a fetch is, when SelectionFetch ends its turn with
///   InMemory (it fetches nothing for one), and again when what the user says
///   of its layer's series changes (ProjectLayerListModel::settingsChanged).
///   Its footer names the layer instead of the fetch's age. In another line
///   style (ProjectLayerListModel::lineStyleChanged) its chart is drawn anew,
///   and nothing is displayed again.
/// - retry() and cancel() are SelectionFetch's, and so is refresh() but for its
///   condition.
///
/// Registered for QML by ui as the uncreatable type `Details`. GUI thread.
/// Not final: QML's registration derives from it.
class Details : public QObject {
  Q_OBJECT
  Q_PROPERTY(mov::app::Details::Kind kind READ kind NOTIFY stateChanged FINAL)
  /// There is a chart to show and to expand: Ready.
  Q_PROPERTY(bool hasChart READ has_chart NOTIFY stateChanged FINAL)
  /// Newer data than those shown are being fetched, or the gauge beside the
  /// run's station that is shown, with the progress below.
  Q_PROPERTY(bool refreshing READ refreshing NOTIFY stateChanged FINAL)
  /// Why refresh() does nothing now, for its button: "Data are on their way",
  /// "The data come from a file"; empty when it does.
  Q_PROPERTY(QString refreshNote READ refreshNote NOTIFY stateChanged FINAL)
  /// "Not refreshed: Couldn't reach NOAA CO-OPS", while the data from before,
  /// the station's or its gauge's, are shown for want of newer ones; empty
  /// otherwise.
  Q_PROPERTY(QString notRefreshed READ notRefreshed NOTIFY stateChanged FINAL)
  // Loading, a refresh, and the fetch of a run's gauge.
  Q_PROPERTY(QString loadingTitle READ loadingTitle NOTIFY headerChanged FINAL)
  /// Whether the step's progress is known (a bar, not a spinner).
  Q_PROPERTY(bool progressKnown READ progressKnown NOTIFY stateChanged FINAL)
  /// The fetch's fraction done, over its steps: 0 to 1.
  Q_PROPERTY(
      double progressFraction READ progressFraction NOTIFY stateChanged FINAL)
  /// "Step 1 of 2 · 3 of 5 requests", "Waiting for other requests"
  /// (progress_words).
  Q_PROPERTY(QString progressText READ progressText NOTIFY stateChanged FINAL)
  /// The same for the footer while refreshing: "Refreshing · 3 of 5 requests",
  /// or "Fetching · ..." of a gauge that was not here before.
  Q_PROPERTY(
      QString refreshingText READ refreshingText NOTIFY stateChanged FINAL)
  // Unlisted, NotOffered, Failed, Stalled, Cancelled and Empty.
  Q_PROPERTY(QString messageTitle READ messageTitle NOTIFY stateChanged FINAL)
  Q_PROPERTY(QString messageBody READ messageBody NOTIFY stateChanged FINAL)
  Q_PROPERTY(
      QString messageDetails READ messageDetails NOTIFY stateChanged FINAL)
  /// Failed, Stalled, Cancelled and HeldBack offer Retry (can_retry), the last
  /// one as "Load".
  Q_PROPERTY(bool canRetry READ canRetry NOTIFY stateChanged FINAL)
  /// The message's, or notRefreshed's.
  Q_PROPERTY(mov::app::Severity::Level severity READ severity NOTIFY
                 stateChanged FINAL)
  // The header: the selected station.
  /// The station's source: "NOAA CO-OPS", "USGS", "NDBC", or a project
  /// station's layer name.
  Q_PROPERTY(QString sourceName READ sourceName NOTIFY headerChanged FINAL)
  /// "noaa_coops", "usgs", "ndbc" or "project" (station_facts.hpp): with
  /// sourceColor, Tokens.sourceStyle gives the badge's color and glyph.
  Q_PROPERTY(QString sourceToken READ sourceToken NOTIFY headerChanged FINAL)
  /// A project station's layer color; none for a catalog station.
  Q_PROPERTY(mov::app::LayerColor sourceColor READ sourceColor NOTIFY
                 headerChanged FINAL)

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
  /// "Updated 2 min ago", refreshed every age_refresh; of a session's answer
  /// when it was fetched, "Saved Dec 20, 14:05". Of a project station its
  /// layer, "From Fine mesh", and of a run's beside a network's gauge that one
  /// and the age of its data, too: "From Fine mesh · Pensacola (NOAA CO-OPS)
  /// updated 2 min ago".
  Q_PROPERTY(QString fetchAge READ fetchAge NOTIFY fetchAgeChanged FINAL)
  /// The chart of the series. The panel draws Chart::panel, the expanded
  /// chart Chart::expanded.
  Q_PROPERTY(mov::app::Chart* chart READ chart CONSTANT FINAL)
  Q_PROPERTY(mov::app::SeriesListModel* series READ series CONSTANT FINAL)
  Q_PROPERTY(mov::app::StatListModel* stats READ stats CONSTANT FINAL)

 public:
  /// The state's alternative, for QML.
  enum class Kind : quint8 {
    Empty,
    Unlisted,
    NotOffered,
    Loading,
    Ready,
    Failed,
    Stalled,
    Cancelled,
    HeldBack,
  };
  Q_ENUM(Kind)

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

  /// Fetches the selected station again (SelectionFetch::ask_network).
  Q_INVOKABLE void retry();
  /// The same, for the data shown or in place of a Retry; of a project station,
  /// which nothing is fetched for, its gauge (ModelComparison::refresh). Only
  /// while refreshNote() is empty: so however often it is pressed, one fetch is
  /// under way.
  Q_INVOKABLE void refresh();
  /// Stops the fetch under way (SelectionFetch::cancel), the display of a
  /// refresh's data, or the fetch of a run's gauge: those shown stay.
  Q_INVOKABLE void cancel();

  [[nodiscard]] Kind kind() const;
  [[nodiscard]] bool has_chart() const { return kind() == Kind::Ready; }
  [[nodiscard]] bool refreshing() const;
  [[nodiscard]] QString refreshNote() const;
  [[nodiscard]] QString notRefreshed() const;
  [[nodiscard]] QString loadingTitle() const;
  [[nodiscard]] bool progressKnown() const;
  [[nodiscard]] double progressFraction() const;
  [[nodiscard]] QString progressText() const;
  [[nodiscard]] QString refreshingText() const;
  [[nodiscard]] QString messageTitle() const;
  [[nodiscard]] QString messageBody() const;
  [[nodiscard]] QString messageDetails() const;
  [[nodiscard]] bool canRetry() const;
  [[nodiscard]] Severity::Level severity() const;
  [[nodiscard]] QString sourceName() const;
  [[nodiscard]] QString sourceToken() const;
  [[nodiscard]] LayerColor sourceColor() const;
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
  /// The selected station's chart: its series, then the lines beside it, each
  /// with its owner; series() has a row for each of them all, stats() tiles of
  /// the station's own alone.
  [[nodiscard]] Chart* chart() noexcept { return &chart_; }
  [[nodiscard]] const Chart* chart() const noexcept { return &chart_; }
  [[nodiscard]] SeriesListModel* series() noexcept { return &series_; }
  /// Of the chart's whole time; ComparisonCard::tiles are those to show.
  [[nodiscard]] StatListModel* stats() noexcept { return &stats_; }
  /// Which of the shown station's tiles, of any time, are drawn in the color of
  /// its layer; nullopt for none.
  [[nodiscard]] std::optional<Recolored> stats_recolored() const {
    const Ready* const shown = ready();
    return shown != nullptr ? recolored(*shown) : std::nullopt;
  }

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
  void on_outcome(FetchGeneration generation, const SelectionOutcome& outcome);
  void on_selection_changed();
  void on_display_changed();
  /// Displays a shown station of `layer` again, as its settings are now.
  void on_layer_settings(view::LayerId layer);
  /// The lines beside the shown station are others.
  void on_lines_changed();
  /// What the user is told of the gauge beside it changed.
  void on_comparison_changed();
  /// A project layer came, went, or has another name or color.
  void on_layers_changed();
  /// Ends the refresh, or else shows `state`.
  void end_without_data(DetailsState state);
  /// refresh_ changed.
  void tell_refresh();
  /// The refresh is over without newer data. `why` is nullopt when the user
  /// knows.
  void end_refresh(std::optional<NotRefreshed> why);
  /// The refresh under way; null without one.
  [[nodiscard]] const Refreshing* under_refresh() const noexcept {
    return std::get_if<Refreshing>(&refresh_);
  }
  /// The progress of what is on its way; nullopt when nothing is.
  [[nodiscard]] std::optional<FetchProgress> progress() const;
  /// The shown station's own; and its gauge's, while a run's is shown.
  [[nodiscard]] std::optional<FetchProgress> own_progress() const;
  [[nodiscard]] std::optional<FetchProgress> gauge_progress() const;
  /// Why the data of the gauge beside a run's station are not newer; nullopt
  /// when they are, or none are shown.
  [[nodiscard]] std::optional<WhyNotRefreshed> gauge_not_refreshed() const;
  /// The gauge's answer whose line is shown; null without one.
  [[nodiscard]] const FetchedArrival* gauge_shown() const;
  /// Shows the last Ready again, or Cancelled.
  void on_cancelled();
  void on_restored(const Restored& restored);
  /// Shows `shown`, the last Ready, again as the user left it.
  void show_again(Ready shown);

  /// Whether a display of `arrival` in `inputs` is what is to be shown now.
  [[nodiscard]] bool is_current(const Arrival& arrival,
                                const DisplayInputs& inputs) const;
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
  /// Puts state_ on the models and `content`, which is of it, on the chart,
  /// then emits stateChanged. Nothing may follow it that takes the state for
  /// the one put on: a slot may have changed it.
  void show_state(ChartContent content, const ContentPolicy& policy);
  /// Gives chart_ `content`, and what it had to the pool: the chart is often
  /// the last owner of a line's series.
  void put_on_chart(ChartContent content, const ContentPolicy& policy);
  /// app::composed of `ready` in the style of its layer and the lines beside
  /// it now; without them while those are being made.
  [[nodiscard]] ChartContent chart_of(const Ready& ready,
                                      std::span<const ChartSeries> before);
  /// Has what stands beside `subject` found, without a word of it yet: the
  /// caller composes the chart and tells.
  void show_beside(std::optional<ComparisonSubject> subject);
  /// Composes the chart again, in the window as it is, unless a display under
  /// way will.
  void recompose();
  /// Of a run's station, its compared series and its layer's look.
  [[nodiscard]] std::optional<ComparedRun> compared_run(
      const Ready& ready) const;
  /// That series' tiles have its layer's color.
  [[nodiscard]] std::optional<Recolored> recolored(const Ready& ready) const;
  /// The last Ready and how the user left its chart, the lines beside it
  /// included; nullopt without one, or when its chart had no time to show.
  [[nodiscard]] std::optional<LastChart> last_chart() const;
  /// The message of a state that has one.
  [[nodiscard]] std::optional<Message> message() const;
  /// The message of `state`, of data asked of `provider` that are `published`
  /// so.
  [[nodiscard]] static std::optional<Message> message_of(
      const DetailsState& state, const QString& provider,
      view::Published published);
  /// How old `arrival` is: "Updated 2 min ago", "Saved Dec 20, 14:05".
  [[nodiscard]] QString age_of(const FetchedArrival& arrival) const;
  [[nodiscard]] const Ready* ready() const noexcept {
    return std::get_if<Ready>(&state_);
  }

  const Selection* selection_;
  const Query* query_;
  const DisplaySetting* display_;
  SelectionFetch* fetch_;
  ModelComparison* comparison_;
  StationSources sources_;
  const Clock* clock_;
  DetailsState state_;
  /// Of the data shown: something only while Ready.
  std::variant<std::monostate, Refreshing, NotRefreshed> refresh_;
  /// The last Ready of the station selected, for Cancel to show again and
  /// for content_policy, and how the user had left its chart when it left the
  /// screen (while it is shown, the chart knows).
  struct LastReady {
    Ready ready;
    std::optional<LastChart> left;
  };
  std::optional<LastReady> last_;
  /// A display that is made and waits for the lines beside it, which are being
  /// made in its units.
  std::optional<Ready> held_;
  /// Within show_beside, whose caller composes the chart and tells of it.
  bool comparing_ = false;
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
  /// Within show_state, which tells of the state itself, once the chart, the
  /// rows and the tiles are all of it.
  bool showing_ = false;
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

}  // namespace mov::app

// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QList>
#include <QObject>
#include <QPointF>
#include <QStringList>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>

#include "mov/app/chart_content.hpp"
#include "mov/app/chart_drawing.hpp"
#include "mov/app/chart_frame_models.hpp"
#include "mov/app/chart_keys.hpp"
#include "mov/app/chart_models.hpp"
#include "mov/app/chart_panes.hpp"
#include "mov/app/chart_readout.hpp"
#include "mov/app/chart_values.hpp"
#include "mov/app/timer.hpp"
#include "mov/core/time.hpp"
#include "mov/view/viewport.hpp"

namespace mov::app {

class Chart;

/// What a surface computed since the last take_costs, for the tests and the
/// chart benchmark (docs/chart-design.md §4, K3).
struct SurfaceCosts {
  /// Turns that drew the lines and ticks (level 1), that drew the overview,
  /// and that read the crosshair (level 2; every drawing reads it too).
  std::uint32_t drawings = 0;
  std::uint32_t overviews = 0;
  std::uint32_t readouts = 0;
  /// The time they took, words and the models' rows included, and the time to
  /// publish them (the models' signals and every slot on them). Chart's
  /// description, made when the window has settled, is in none.
  std::chrono::nanoseconds drawing{};
  std::chrono::nanoseconds overview{};
  std::chrono::nanoseconds readout{};
  std::chrono::nanoseconds publishing{};
};

/// One drawing of a Chart (docs/chart-design.md §6.1, K5): the Details
/// panel's or the expanded chart's, with its size, its crosshair and its
/// frame. The frame is everything QML draws: the window, the panes, the
/// lines, the ticks, the crosshair and the readout.
///
/// **One frame, one window.** Every part of a frame comes from one content,
/// one window and one reading of the clock. A frame is computed whole, then
/// published in one go (ChartListModel): a slot on any of its signals reads
/// the whole old frame or the whole new one, and a view made in one follows
/// the models from there.
///
/// **One frame a turn.** An input (the chart's signals, setGeometry, the
/// crosshair's setters) computes nothing. It marks what it invalidates and
/// arms a zero timer, which computes one frame on the next turn of the event
/// loop, whatever the number of inputs. An input that a slot gives while a
/// frame is published goes into the turn after. In the application the timer
/// is ui::FrameTimerSource's, so a turn is one of the window's frames. There
/// are two levels:
/// 1. the drawing: content, visibility, window, layout, geometry, or now
///    crossing an end of the window. It is followed by the readout;
/// 2. the readout: crosshair and the minute's tick. The lines and ticks stay
///    as they are, so a hover never refills a line.
///
/// While not active a surface remembers what is invalid and computes nothing,
/// but for one frame: when the chart is cleared it lets go of the one it
/// shows, so that no station's lines outlive it until the surface is shown
/// again.
///
/// GUI thread. Owned by its Chart. Registered for QML by ui as the
/// uncreatable type `ChartSurface`. Not final: QML's registration derives from
/// it.
class ChartSurface : public QObject {
  Q_OBJECT
  /// Whether anyone looks at it. Starts false; the QML item that shows the
  /// surface sets it, and until then the surface draws nothing. The panel's
  /// goes inactive while the expanded chart is open. A surface that goes
  /// inactive drops its crosshair, the pointer's and the keyboard's: it belongs
  /// to whoever looked at the surface, and whoever looks next finds none.
  Q_PROPERTY(bool active READ active WRITE setActive NOTIFY activeChanged FINAL)
  /// One pane per station and axis (PaneLayout::stacked), not one per axis:
  /// the expanded chart's switch in compare. Starts false, and is this
  /// surface's own: the panel always overlays.
  Q_PROPERTY(
      bool stacked READ stacked WRITE setStacked NOTIFY stackedChanged FINAL)

  // The drawing: all of these change together, on drawingChanged.
  Q_PROPERTY(
      mov::app::ChartWindow window READ window NOTIFY drawingChanged FINAL)
  /// "CST", or "CST/CDT" when the clocks change in the window.
  Q_PROPERTY(QString zoneText READ zoneText NOTIFY drawingChanged FINAL)
  /// The titles of the panes there is no room for here.
  Q_PROPERTY(
      QStringList omittedPanes READ omittedPanes NOTIFY drawingChanged FINAL)
  /// How many series the panes show: the readout's rows that are `drawn`.
  Q_PROPERTY(
      int drawnSeriesCount READ drawnSeriesCount NOTIFY drawingChanged FINAL)
  Q_PROPERTY(mov::app::TimeTickListModel* ticks READ ticks CONSTANT FINAL)
  Q_PROPERTY(mov::app::PaneListModel* panes READ panes CONSTANT FINAL)
  /// The stations' letters at the lines' ends, in compare.
  Q_PROPERTY(mov::app::LetterListModel* letters READ letters CONSTANT FINAL)
  Q_PROPERTY(QList<mov::app::OverviewDate> overviewDates READ overviewDates
                 NOTIFY overviewChanged FINAL)

  /// What the time labels' spacing is measured on (SurfaceGeometry). It
  /// changes with the content alone, and at most by its zone's repeated hours;
  /// the frame that changes it is still spaced as measured before.
  Q_PROPERTY(mov::app::TimeLabelSamples tickSamples READ tickSamples NOTIFY
                 tickSamplesChanged FINAL)

  // The readout.
  Q_PROPERTY(
      mov::app::ChartCursor cursor READ cursor NOTIFY cursorChanged FINAL)
  Q_PROPERTY(mov::app::NowMark now READ now NOTIFY nowChanged FINAL)
  Q_PROPERTY(mov::app::ReadoutListModel* readout READ readout CONSTANT FINAL)

  /// max_panel_panes, of either surface.
  Q_PROPERTY(int maxPanelPanes READ maxPanelPanes CONSTANT FINAL)

 public:
  /// The most panes the Details panel has room for (Q8).
  static constexpr std::size_t max_panel_panes = 3;
  /// How long the keyboard rests before announced(). Longer than a held key
  /// takes from one repeat to the next, so its steps are not read out one by
  /// one; shorter than its wait before the first repeat, so a held key is
  /// announced where it starts and again where it ends.
  static constexpr std::chrono::milliseconds announce_time{150};

  /// Draws `chart`, which must outlive this object, with at most `max_panes`
  /// panes (nullopt for all).
  ChartSurface(Chart& chart, TimerSource& timers,
               std::optional<std::size_t> max_panes);
  ChartSurface(const ChartSurface&) = delete;
  ChartSurface& operator=(const ChartSurface&) = delete;
  ChartSurface(ChartSurface&&) = delete;
  ChartSurface& operator=(ChartSurface&&) = delete;
  ~ChartSurface() override;

  [[nodiscard]] static int maxPanelPanes() noexcept {
    return static_cast<int>(max_panel_panes);
  }
  [[nodiscard]] bool active() const noexcept { return active_; }
  void setActive(bool active);
  [[nodiscard]] bool stacked() const noexcept {
    return layout_ == PaneLayout::stacked;
  }
  void setStacked(bool stacked);

  /// The room there is. QML calls it on every change of its layout, also
  /// from a slot on this surface's own signals (a new pane has a new height).
  Q_INVOKABLE void setGeometry(const mov::app::SurfaceGeometry& geometry);

  /// Where the time labels of this drawing stand in the plot, given how wide
  /// they are drawn: a label at an end of the plot moves inside it, and of two
  /// too close one stays (view::place_tick_labels). The label "Now" stands
  /// among them under the line at now and takes the place of any it would
  /// touch.
  [[nodiscard]] Q_INVOKABLE mov::app::TimeLabelPlaces placeTimeLabels(
      const mov::app::TimeLabelSizes& sizes) const;

  /// The pointer is over the plot, at `fraction` of its width (clamped to
  /// it; NaN, a place in a plot without a width, is clearHover). It takes the
  /// crosshair from the keyboard once it moves: a resting pointer, for which Qt
  /// Quick may repeat a hover when the items under it change, does not.
  Q_INVOKABLE void setHover(double fraction);
  /// The pointer left. A crosshair from the keyboard stays.
  Q_INVOKABLE void clearHover();
  /// The crosshair `samples` samples on (back when negative), and the window
  /// with it when it leaves that. Which samples: chart_keys.hpp. From the
  /// pointer's crosshair it goes on from there; without one, the first step
  /// puts it at the sample nearest the window's middle.
  Q_INVOKABLE void stepCursor(int samples);
  /// The same by `ticks` steps of the time axis, at least one sample.
  Q_INVOKABLE void stepCursorByTick(int ticks);
  /// Takes the keyboard's crosshair away, and returns whether there was one.
  /// This is for Escape: when there was none, the key is left to others. The
  /// pointer's crosshair stays, and is no reason to keep the key.
  ///
  /// One rule with it: a keyboard's crosshair is always in the window. A pan,
  /// or a zoom about another place, that would leave it outside takes it away,
  /// and the next step starts at the window's middle.
  Q_INVOKABLE bool clearKeyedCursor();
  /// Whether hiding the content's series `index` takes a pane away: it is drawn
  /// in one alone, and there is another.
  [[nodiscard]] Q_INVOKABLE bool paneGoesWith(int index) const;
  /// A key moved the window: it is announced once the keys rest, in place of
  /// the crosshair.
  Q_INVOKABLE void announceWindow();

  /// Where the keyboard's crosshair stands, or stood when a content came of
  /// which no series is shown (waiting_). nullopt without one, and for the
  /// pointer's.
  [[nodiscard]] std::optional<core::Time> keyed() const;
  /// Puts the keyboard's crosshair back at `at`, for Chart::set_content alone,
  /// whose contentChanged then moves it to a sample. The pointer's stays.
  void restore_keyed(std::optional<core::Time> at);

  /// Series `index`'s lines and lone points in this frame: x in milliseconds
  /// since the epoch, y in its unit. Empty for a series that is not drawn or
  /// not there. A copy that shares the points, so it stays as it is when the
  /// next frame comes. They differ from drawingChanged on.
  ///
  /// The line feeder reads drawing() and overview_drawing() instead. None is
  /// for QML: qmllint and qmlcachegen 6.11.3 crash on QML that calls a method
  /// returning a list of lists.
  [[nodiscard]] QList<QList<QPointF>> lines(int index) const;
  [[nodiscard]] QList<QPointF> markers(int index) const;
  /// The same over the whole span, for the overview. They differ from
  /// overviewChanged on.
  [[nodiscard]] QList<QList<QPointF>> overview_lines(int index) const;
  [[nodiscard]] QList<QPointF> overview_markers(int index) const;

  [[nodiscard]] const ChartWindow& window() const noexcept { return window_; }
  [[nodiscard]] QString zoneText() const;
  [[nodiscard]] QStringList omittedPanes() const;
  [[nodiscard]] int drawnSeriesCount() const;
  [[nodiscard]] TimeTickListModel* ticks() noexcept { return models_.ticks(); }
  [[nodiscard]] PaneListModel* panes() noexcept { return models_.panes(); }
  [[nodiscard]] LetterListModel* letters() noexcept {
    return models_.letters();
  }
  [[nodiscard]] const OverviewAxis& overview() const noexcept {
    return overview_.axis;
  }
  [[nodiscard]] const QList<OverviewDate>& overviewDates() const noexcept {
    return overview_.dates;
  }
  [[nodiscard]] const TimeLabelSamples& tickSamples() const noexcept {
    return tick_samples_;
  }
  [[nodiscard]] const ChartCursor& cursor() const noexcept {
    return readout_.cursor;
  }
  [[nodiscard]] const NowMark& now() const noexcept { return readout_.now; }
  [[nodiscard]] ReadoutListModel* readout() noexcept {
    return models_.readout();
  }

  /// This frame's drawing and overview, for the line feeder; no drawing when
  /// the chart has nothing to draw. The next frame replaces them: a reference
  /// into one is good until this returns to the event loop.
  [[nodiscard]] const std::optional<Drawing>& drawing() const noexcept {
    return drawing_;
  }
  [[nodiscard]] const Overview& overview_drawing() const noexcept {
    return overview_;
  }

  /// What was computed since the last call, and starts counting anew.
  [[nodiscard]] SurfaceCosts take_costs() noexcept;

 Q_SIGNALS:
  void activeChanged();
  void stackedChanged();
  /// A new drawing: the window, the panes, the ticks, and lines() and
  /// markers() of any series, which are to be refilled. A frame that only
  /// moves the crosshair or the line at now does not send it.
  void drawingChanged();
  /// overview(), overview_lines() and overview_markers() differ. Apart from
  /// drawingChanged, because a pan or a zoom changes the drawing in every
  /// frame and the overview never: its lines are not to be refilled then.
  void overviewChanged();
  void tickSamplesChanged();
  /// The crosshair or its readout differ.
  void cursorChanged();
  /// The line at now moved.
  void nowChanged();
  /// What the keyboard did has rested for announce_time: `text` for a screen
  /// reader, the crosshair's readout, or the window after announceWindow. Once
  /// for what changed together, with the last of it. Never for the pointer's
  /// crosshair, nor while the surface is not active.
  void announced(const QString& text);

 private:
  /// What the next frame must compute anew. The readout is not listed: every
  /// frame reads it.
  struct Stale {
    bool drawing = false;
    bool overview = false;
  };

  /// A frame computed and not shown yet.
  struct Next {
    struct Redrawn {
      /// nullopt when the chart has no window.
      std::optional<Drawing> drawing;
      ChartWindow window;
      TimeLabelSamples tick_samples;
      FrameModels::DrawingRows rows;
    };
    /// nullopt when the shown drawing stays.
    std::optional<Redrawn> redrawn;
    /// nullopt when the shown one stays.
    std::optional<Overview> overview;
    Readout readout;
    FrameModels::Rows readout_rows;
  };

  /// Other series are drawn: the content, the visibility or the layout
  /// changed.
  void on_series_changed(Stale what);
  /// The next frame computes `what`, and the readout.
  void invalidate(Stale what);
  /// Whether a frame is to be computed: one is due, and the surface is active
  /// or still shows a chart that has been cleared.
  [[nodiscard]] bool has_work() const;
  /// Has the next turn compute it.
  void arm();

  /// Computes one frame and shows it.
  void run_turn();
  [[nodiscard]] Next::Redrawn redraw(core::Time now);
  void publish(Next next);

  [[nodiscard]] PaneChoice panes_drawn() const;
  void set_cursor(const view::Cursor& cursor);
  /// The window or the samples are others: a keyboard's crosshair outside the
  /// window goes, a waiting one too.
  void drop_unseen_keyed();
  /// What the keyboard moved.
  enum class Keyed : std::uint8_t { crosshair, window };
  void rest_then_announce(Keyed what);
  void announce();
  void step(const KeyStep& step);

  Chart* chart_;
  std::optional<std::size_t> max_panes_;
  bool active_ = false;
  PaneLayout layout_ = PaneLayout::overlay;
  SurfaceGeometry geometry_;
  view::Cursor cursor_;
  /// Where the keyboard's crosshair stood before a content of which no series
  /// is shown. In compare a hidden member can be the first to land again after
  /// a refresh. It comes back with the first series that is shown, unless the
  /// pointer, Escape or the window's leaving it comes before. nullopt while
  /// cursor_ is the keyboard's or the pointer's. One that goes because its last
  /// series was hidden does not wait: that was the user's doing.
  std::optional<core::Time> waiting_;
  /// Where the pointer was last seen; nullopt while it is not over the plot.
  std::optional<double> pointer_;

  bool frame_due_ = true;
  Stale stale_{.drawing = true, .overview = true};
  /// The content or the layout changed after drawing_ was made: its panes are
  /// not those of the next drawing, which keeps none of their ranges.
  bool panes_are_new_ = true;
  std::unique_ptr<Timer> next_turn_;
  std::unique_ptr<Timer> keys_rest_;
  /// What keys_rest_ announces: the last thing a key moved.
  Keyed keyed_last_ = Keyed::crosshair;
  SurfaceCosts costs_;

  // The frame.
  std::optional<Drawing> drawing_;
  ChartWindow window_;
  TimeLabelSamples tick_samples_;
  Overview overview_;
  Readout readout_;
  FrameModels models_{*this};
};

}  // namespace mov::app

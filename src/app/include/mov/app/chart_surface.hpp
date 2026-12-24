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
#include <span>
#include <vector>

#include "mov/app/chart_content.hpp"
#include "mov/app/chart_drawing.hpp"
#include "mov/app/chart_models.hpp"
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
  /// The time they took, and the time to publish them (the models' signals
  /// and every slot on them).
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
/// frame is published goes into the turn after. There are two levels:
/// 1. the drawing: content, visibility, window, layout, geometry, or now
///    crossing an end of the window. It is followed by the readout;
/// 2. the readout: crosshair and the minute's tick. The lines and ticks stay
///    as they are, so a hover never refills a line.
///
/// While not active a surface remembers what is invalid and computes nothing.
///
/// GUI thread. Owned by its Chart. Registered for QML by ui as the
/// uncreatable type `ChartSurface`. Not final: QML's registration derives from
/// it.
class ChartSurface : public QObject {
  Q_OBJECT
  /// Whether anyone looks at it. Starts false; the QML item that shows the
  /// surface sets it, and until then the surface draws nothing. The panel's
  /// goes inactive while the expanded chart is open.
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
  Q_PROPERTY(mov::app::TimeTickListModel* ticks READ ticks CONSTANT FINAL)
  Q_PROPERTY(mov::app::PaneListModel* panes READ panes CONSTANT FINAL)
  Q_PROPERTY(mov::app::OverviewAxis overview READ overview NOTIFY
                 overviewChanged FINAL)

  // The readout.
  Q_PROPERTY(
      mov::app::ChartCursor cursor READ cursor NOTIFY cursorChanged FINAL)
  Q_PROPERTY(mov::app::NowMark now READ now NOTIFY nowChanged FINAL)
  Q_PROPERTY(mov::app::ReadoutListModel* readout READ readout CONSTANT FINAL)

 public:
  /// The most panes the Details panel has room for (Q8).
  static constexpr std::size_t max_panel_panes = 3;

  /// Draws `chart`, which must outlive this object, with at most `max_panes`
  /// panes (nullopt for all).
  ChartSurface(Chart& chart, TimerSource& timers,
               std::optional<std::size_t> max_panes);
  ChartSurface(const ChartSurface&) = delete;
  ChartSurface& operator=(const ChartSurface&) = delete;
  ChartSurface(ChartSurface&&) = delete;
  ChartSurface& operator=(ChartSurface&&) = delete;
  ~ChartSurface() override;

  [[nodiscard]] bool active() const noexcept { return active_; }
  void setActive(bool active);
  [[nodiscard]] bool stacked() const noexcept {
    return layout_ == PaneLayout::stacked;
  }
  void setStacked(bool stacked);

  /// The room there is. QML calls it on every change of its layout, also
  /// from a slot on this surface's own signals (a new pane has a new height).
  Q_INVOKABLE void setGeometry(const mov::app::SurfaceGeometry& geometry);

  /// The pointer is over the plot, at `fraction` of its width (clamped to
  /// it). It takes the crosshair from the keyboard.
  Q_INVOKABLE void setHover(double fraction);
  /// The pointer left. A crosshair from the keyboard stays.
  Q_INVOKABLE void clearHover();
  /// The crosshair `samples` samples on along the primary series (back when
  /// negative), and the window with it when it leaves that. From the
  /// pointer's crosshair it goes on from there; without one, the first step
  /// puts it at the sample nearest the window's middle.
  Q_INVOKABLE void stepCursor(int samples);
  /// The same by `ticks` steps of the time axis, at least one sample.
  Q_INVOKABLE void stepCursorByTick(int ticks);
  /// No crosshair, whoever moved it.
  Q_INVOKABLE void clearCursor();

  /// Series `index`'s lines and lone points in this frame: x in milliseconds
  /// since the epoch, y in its unit. Empty for a series that is not drawn or
  /// not there. A copy that shares the points, so it stays as it is when the
  /// next frame comes. They differ from drawingChanged on.
  ///
  /// This is the line feeder's way to them. The lines are not Q_INVOKABLE:
  /// qmllint and qmlcachegen 6.11.3 crash on QML that calls a method returning
  /// a list of lists. The markers are a Repeater's model.
  [[nodiscard]] QList<QList<QPointF>> lines(int index) const;
  [[nodiscard]] Q_INVOKABLE QList<QPointF> markers(int index) const;
  /// The same over the whole span, for the overview. They differ from
  /// overviewChanged on.
  [[nodiscard]] QList<QList<QPointF>> overview_lines(int index) const;
  [[nodiscard]] Q_INVOKABLE QList<QPointF> overviewMarkers(int index) const;

  [[nodiscard]] const ChartWindow& window() const noexcept { return window_; }
  [[nodiscard]] QString zoneText() const;
  [[nodiscard]] QStringList omittedPanes() const;
  [[nodiscard]] TimeTickListModel* ticks() noexcept { return &ticks_; }
  [[nodiscard]] PaneListModel* panes() noexcept { return &panes_; }
  [[nodiscard]] const OverviewAxis& overview() const noexcept {
    return overview_.axis;
  }
  [[nodiscard]] const ChartCursor& cursor() const noexcept {
    return readout_.cursor;
  }
  [[nodiscard]] const NowMark& now() const noexcept { return readout_.now; }
  [[nodiscard]] ReadoutListModel* readout() noexcept { return &readout_rows_; }

  /// This frame's drawing, for the tests and the benchmark; nullopt when the
  /// chart has nothing to draw. The next frame replaces it: a reference into
  /// it is good until this returns to the event loop.
  [[nodiscard]] const std::optional<Drawing>& drawing() const noexcept {
    return drawing_;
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
  /// overview(), overview_lines() and overviewMarkers() differ. Apart from
  /// drawingChanged, because a pan or a zoom changes the drawing in every
  /// frame and the overview never: its lines are not to be refilled then.
  void overviewChanged();
  /// The crosshair or its readout differ.
  void cursorChanged();
  /// The line at now moved.
  void nowChanged();

 private:
  /// What the next frame must compute anew. A new drawing takes a new readout
  /// with it.
  struct Stale {
    bool drawing = false;
    bool overview = false;
    bool readout = false;
    [[nodiscard]] bool any() const noexcept {
      return drawing or overview or readout;
    }
  };

  /// A frame computed and not shown yet.
  struct Next {
    /// Whether `drawing` and `window` replace the shown ones; else they are
    /// empty and those stay.
    bool redrawn = false;
    std::optional<Drawing> drawing;
    ChartWindow window;
    /// nullopt when the shown one stays.
    std::optional<Overview> overview;
    Readout readout;
  };

  void on_content_changed();
  void invalidate(Stale what);
  /// Has the next turn compute what is stale, if this surface is active.
  void arm();

  void compute_frame();
  /// The chart drawn anew; nullopt when it has no window.
  [[nodiscard]] std::optional<Drawing> draw(core::Time now) const;
  void publish(Next next);
  /// The model of the value ticks of the pane with this key.
  [[nodiscard]] ValueTickListModel& value_ticks_of(std::size_t key);

  void set_cursor(const view::Cursor& cursor);
  /// The crosshair's time; nullopt without one.
  [[nodiscard]] std::optional<core::Time> cursor_time() const;
  /// The times of the primary series, which the keyboard steps along; none
  /// when no series is shown. Read them before anything changes the chart.
  [[nodiscard]] std::span<const core::Time> keyboard_times() const;
  /// Puts the keyboard's crosshair at `at` and the window around it.
  void key_cursor_to(core::Time at);

  Chart* chart_;
  std::optional<std::size_t> max_panes_;
  bool active_ = false;
  PaneLayout layout_ = PaneLayout::overlay;
  SurfaceGeometry geometry_;
  view::Cursor cursor_;

  Stale stale_{.drawing = true, .overview = true, .readout = true};
  /// The content or the layout changed after drawing_ was made: its panes are
  /// not those of the next drawing, which keeps none of their ranges.
  bool panes_are_new_ = true;
  std::unique_ptr<Timer> next_turn_;
  SurfaceCosts costs_;

  // The frame.
  std::optional<Drawing> drawing_;
  ChartWindow window_;
  Overview overview_;
  Readout readout_;
  TimeTickListModel ticks_;
  PaneListModel panes_;
  ReadoutListModel readout_rows_;
  /// By pane key, made when a pane first shows; children of this object. They
  /// never go while it lives, so a delegate that outlives its pane by a moment
  /// still has its model.
  std::vector<ValueTickListModel*> value_ticks_;
};

}  // namespace mov::app

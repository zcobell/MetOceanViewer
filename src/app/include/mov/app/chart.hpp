// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QList>
#include <QObject>
#include <QString>
#include <chrono>
#include <cstddef>
#include <memory>
#include <optional>
#include <variant>
#include <vector>

#include "mov/app/chart_content.hpp"
#include "mov/app/clock.hpp"
#include "mov/app/timer.hpp"
#include "mov/core/time.hpp"
#include "mov/view/compare_slot.hpp"
#include "mov/view/viewport.hpp"

/// The chart, from the values that go in to what QML draws, a header each:
///
///   chart_content   what a chart shows: series, zone, span. A feed (Details,
///                   compare) makes one;
///   chart_color     whose color a series has, for Tokens and the painter;
///   chart           Chart holds it, with the visibility and the window;
///   chart_surface   ChartSurface, one drawing of a Chart: size, crosshair and
///                   the frame that QML and the line feeder read;
///   chart_values    the frame's gadgets, and the geometry QML gives;
///   chart_models    the frame's list models (chart_frame_models: together);
///   chart_drawing   make_drawing: lines, panes and ticks over one window;
///   chart_letters   line_letters: compared stations' letters at their lines'
///                   ends in a drawing;
///   chart_readout   make_readout: what the crosshair reads off a drawing;
///   chart_table_model  the window's samples as a table's rows;
///   chart_panes, chart_keys, chart_words
///                   which series are drawn, where the arrow keys go, texts;
///   chart_picture   the same drawing laid out for an image, on the pool.
///
/// A feed needs the first two, a line layer chart_surface, the QML panes
/// chart_surface, chart_values and chart_models. From chart_drawing on they
/// are pure functions that a surface runs.
///
/// A new mark is drawn twice, once each for the screen and an image:
///   screen  a value in chart_values that ChartSurface publishes, and an item
///           of its own in src/ui/qml/chart (NowMark, NowLine.qml);
///   image   a shape or a text of ChartPicture (chart_picture), and its paint
///           in mov/ui/chart/chart_painter.hpp.
///
/// In the QObjects a camelCase name is QML's and a snake_case one is C++'s.
namespace mov::app {

class ChartSurface;

/// What of a chart outlives its content: the window shown, which series are
/// visible and the keyboard's crosshair. Details takes it before a fetch
/// clears the chart, to show the next display as the user left the last.
struct ChartState {
  view::Viewport viewport;
  std::vector<bool> visible;
  /// Where the keyboard's crosshair stands in the panel; nullopt for none. The
  /// pointer's is a place on the screen, not a part of what is shown, and the
  /// expanded chart's goes when that closes, as it does for a fetch.
  std::optional<core::Time> keyed{};
  friend bool operator==(const ChartState&, const ChartState&) = default;
};

/// Something else to look at: the whole span, each series at its first
/// visibility.
struct Reset {};
/// The chart as it was left (Chart::state()), whether or not a fetch has
/// cleared it meanwhile: `state`'s window, clamped into the span, its
/// visibility (each series' first one if their number differs) and its
/// keyboard's crosshair in the panel, at the nearest sample, unless the pointer
/// has taken it meanwhile.
struct Restore {
  ChartState state;
};
/// What set_content does with the window and the visibility.
using ContentPolicy = std::variant<Reset, Restore>;

/// A chart (docs/chart-design.md §6.1, K5, K19): its content, the window shown
/// and the flags it draws by, one for each series. Its two surfaces, the
/// panel's and the expanded chart's, draw it. Whoever lists its series (the
/// Details chips, the expanded chart's legend) reads and writes the flags
/// here.
///
/// In Details these are the only flags. In compare the CompareSet decides who
/// is shown, since a member has its flag before it has a line. CompareChartFeed
/// keeps the two flags equal, whichever is written.
///
/// Every setter changes all of its state first and then emits, so a slot
/// always sees a whole chart and may call any setter. set_content may run at
/// any time, also inside a signal; when it returns, all of Chart's own state
/// is new. Only the surfaces' frames follow on their next turn of the event
/// loop.
///
/// Not to be destroyed from a slot on its own signals or its surfaces'.
///
/// GUI thread. Registered for QML by ui as the uncreatable type `Chart`. Not
/// final: QML's registration derives from it.
class Chart : public QObject {
  Q_OBJECT
  Q_MOC_INCLUDE("mov/app/chart_surface.hpp")
  /// The Details panel's drawing: at most ChartSurface::max_panel_panes panes.
  Q_PROPERTY(mov::app::ChartSurface* panel READ panel CONSTANT FINAL)
  /// The expanded chart's: every pane, and the overview.
  Q_PROPERTY(mov::app::ChartSurface* expanded READ expanded CONSTANT FINAL)
  /// The chart in words, for its accessible description: the shown series
  /// and their range in the window, the hidden ones, the window with its
  /// zone. It follows the window once that has been still for settle_time, so
  /// a pan is not read out frame by frame; anything else changes it at once.
  Q_PROPERTY(
      QString description READ description NOTIFY descriptionChanged FINAL)
  /// The letter of the compared station whose line stands out; empty for none.
  Q_PROPERTY(QString highlightedLetter READ highlightedLetter NOTIFY
                 highlightedChanged FINAL)
  /// Whether an image of the chart is laid out stacked (image_layout).
  Q_PROPERTY(
      bool imageStacked READ imageStacked NOTIFY imageLayoutChanged FINAL)
  /// The debuts (Debut::serial) among the content's series that no view has
  /// begun to show, in rising order. The view that shows the chart draws their
  /// lines in and calls seeDebuts().
  Q_PROPERTY(
      QList<int> unseenDebuts READ unseenDebuts NOTIFY debutsChanged FINAL)

 public:
  /// How long the window must be still before the description follows it.
  static constexpr std::chrono::milliseconds settle_time{500};
  /// How often nowChanged() comes while now is before the span's end.
  static constexpr std::chrono::minutes now_step{1};

  /// `clock` and `timers` must outlive this object.
  Chart(const Clock& clock, TimerSource& timers, QObject* parent = nullptr);
  Chart(const Chart&) = delete;
  Chart& operator=(const Chart&) = delete;
  Chart(Chart&&) = delete;
  Chart& operator=(Chart&&) = delete;
  ~Chart() override;

  /// Shows `content`. An empty ChartContent clears the chart.
  void set_content(ChartContent content, const ContentPolicy& policy);

  [[nodiscard]] const ChartContent& content() const noexcept {
    return content_;
  }
  /// One flag per series of the content.
  [[nodiscard]] const std::vector<bool>& visibility() const noexcept {
    return visible_;
  }
  /// The window shown; nullopt exactly when the content has no span.
  [[nodiscard]] const std::optional<view::Viewport>& viewport() const noexcept {
    return viewport_;
  }
  /// The window, the visibility and the keyboard's crosshair, for Restore;
  /// nullopt without a window.
  [[nodiscard]] std::optional<ChartState> state() const;
  /// The clock's reading.
  [[nodiscard]] core::Time now() const { return clock_->now(); }

  [[nodiscard]] ChartSurface* panel() const noexcept { return panel_.get(); }
  [[nodiscard]] ChartSurface* expanded() const noexcept {
    return expanded_.get();
  }
  [[nodiscard]] const QString& description() const noexcept {
    return description_;
  }
  /// How an image of the chart lays it out: as the user sees it. So stacked
  /// only while the expanded chart is open and stacked, since the panel always
  /// overlays.
  [[nodiscard]] PaneLayout image_layout() const;
  [[nodiscard]] bool imageStacked() const {
    return image_layout() == PaneLayout::stacked;
  }

  /// The debut of data that a fetch has just brought, for the series of a
  /// content to come: later than any before.
  [[nodiscard]] Debut new_debut() noexcept { return {.serial = ++debuts_}; }
  [[nodiscard]] const QList<int>& unseenDebuts() const noexcept {
    return unseen_debuts_;
  }
  /// A view has begun to show the content: no line of it makes a debut again.
  Q_INVOKABLE void seeDebuts();

  /// Shows or hides series `index` of the content; one that is not there is
  /// ignored.
  Q_INVOKABLE void setVisible(int index, bool visible);
  /// The same of all at once, a flag for each series of the content.
  void set_visibility(std::vector<bool> visible);

  /// Has the line of the compared station in `slot` stand out, or none. It
  /// outlives the content: the station may have a line later.
  void set_highlighted(std::optional<view::CompareSlot> slot);
  [[nodiscard]] QString highlightedLetter() const;

  // After a zoom or a pan from the keyboard, call describeNow().

  /// The window `factor` times as wide (below 1 zooms in) about the point at
  /// `fraction` of its width: a wheel turn or a pinch at the pointer.
  Q_INVOKABLE void zoomAt(double fraction, double factor);
  /// The window moved by `fraction` of its width: a drag's translation as a
  /// share of the pane, or half a window for Page Down.
  Q_INVOKABLE void panBy(double fraction);
  /// The window at the span's start, or its end, as wide as it is.
  Q_INVOKABLE void panToStart();
  Q_INVOKABLE void panToEnd();
  /// The window as wide as it is with its start at a time, or with another
  /// start or end and the other kept: the overview's band and its handles. In
  /// milliseconds since the epoch, as ChartWindow has them. Times and not
  /// steps, since a surface's window may be a turn behind this one: what the
  /// hand asks for twice moves the window once. A time outside the span is the
  /// span's end there, and no window gets narrower than the least one
  /// (view::Viewport::with_start).
  Q_INVOKABLE void panStartTo(qint64 start_ms);
  Q_INVOKABLE void setWindowStart(qint64 start_ms);
  Q_INVOKABLE void setWindowEnd(qint64 end_ms);
  /// The window from the one time to the other, within the span.
  void set_window(const core::TimeRange& window);
  /// The whole span again.
  Q_INVOKABLE void resetZoom();
  /// Brings `at` into the window: half a window its way, or centered on it
  /// where that is not enough. Nothing when it is inside already.
  void bring_into_window(core::Time at);

  /// Words the description now, without waiting for the window to settle:
  /// after a zoom or a pan from the keyboard.
  Q_INVOKABLE void describeNow();

 Q_SIGNALS:
  /// set_content was called and nothing has changed yet: the content, the
  /// visibility and the window are still the old ones. For list models,
  /// whose reset must begin before their rows change.
  void contentAboutToChange();
  /// Another content, and with it the visibility and the window.
  void contentChanged();
  /// Series were shown or hidden. Which ones is not said: a slot before may
  /// have set other content, where its index would be another series or none.
  void visibilityChanged();
  /// Another window over the same content.
  void viewportChanged();
  void descriptionChanged();
  void highlightedChanged();
  /// The expanded chart opened, closed or was laid out anew, and with it
  /// perhaps image_layout().
  void imageLayoutChanged();
  /// A minute passed while the span was not all in the past.
  void nowChanged();
  void debutsChanged();

 private:
  /// The window shown is `next`, if that is another one.
  void show_window(const view::Viewport& next);
  /// Words the description anew, and stops waiting for the window to settle.
  /// Whether it changed, for the caller to signal.
  [[nodiscard]] bool refresh_description();
  /// Brings unseen_debuts_ to the content.
  void find_debuts();
  /// Has the minute timer run on while now is before the span's end.
  void follow_now();

  const Clock* clock_;
  ChartContent content_;
  std::vector<bool> visible_;
  std::optional<view::CompareSlot> highlighted_;
  std::optional<view::Viewport> viewport_;
  QString description_;
  /// The serials given out, and the last one that a view has shown.
  int debuts_ = 0;
  int seen_debut_ = 0;
  QList<int> unseen_debuts_;
  std::unique_ptr<Timer> settled_;
  std::unique_ptr<Timer> minute_;
  /// Last, so that they go first: they read this chart.
  std::unique_ptr<ChartSurface> panel_;
  std::unique_ptr<ChartSurface> expanded_;
};

}  // namespace mov::app

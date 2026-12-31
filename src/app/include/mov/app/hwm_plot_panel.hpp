// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QList>
#include <QObject>
#include <QString>
#include <QtCore/QtTypes>
#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>

#include "mov/app/hwm_legend.hpp"
#include "mov/app/hwm_plot_keys.hpp"
#include "mov/app/hwm_plot_shown.hpp"
#include "mov/app/hwm_plot_surface.hpp"
#include "mov/app/hwm_plot_types.hpp"
#include "mov/app/hwm_plot_words.hpp"
#include "mov/app/layer_key.hpp"
#include "mov/app/project_layer.hpp"
#include "mov/view/hwm_plot.hpp"
#include "mov/view/hwm_ref.hpp"
#include "mov/view/layer_id.hpp"

namespace mov::app {

class Hover;
class ProjectLayerListModel;
class Selection;
class Timer;
class TimerSource;

/// The scatter plot of a layer of high-water marks: modeled over observed
/// heights, with the statistics, the regression and the band beside it, in the
/// display units.
///
/// Which layer is plotted is here, and only while its card shows. How it is
/// plotted (through zero or not, the band) is the layer's own setting
/// (HwmLayer::plot_settings), so that each layer keeps its own and a saved
/// project has them. What all marks come to together (view::HwmTotals) was
/// worked out on the pool as the layer was read, and the rest follows from it
/// here, so an edit shows in the turn in which the map and the legend do.
///
/// The Details card has room for one of the selected station or mark, the
/// comparison, and this plot. So:
/// - Opening the plot ends comparing, and comparing closes the plot (AppState
///   connects the two panels).
/// - Choosing a station or a mark closes the plot, wherever it is chosen and
///   also when it is the selected one already: the user asks for its card.
/// - The end of the selection leaves the plot. While the plot is open the
///   selection waits behind it: a mark has its ring here, and close() is the
///   way back.
/// - The plot closes with its layer.
/// Comparing, unlike the plot, goes on when a station or a mark is chosen.
///
/// The mark that is pointed at is Hover's, one for map and plot: each rings
/// what is pointed at in the other. What the keys do is to the mark that the
/// plot itself points at, never to the one under a pointer that rests on the
/// map.
///
/// Registered for QML by ui as the uncreatable type `HwmPlotPanel`. GUI thread.
/// Not final: QML's registration derives from it.
class HwmPlotPanel : public QObject {
  Q_OBJECT
  /// A layer is plotted. Without one every text is empty.
  Q_PROPERTY(bool active READ active NOTIFY activeChanged FINAL)
  Q_PROPERTY(mov::app::LayerKey layer READ layer NOTIFY activeChanged FINAL)
  /// The layer's name.
  Q_PROPERTY(QString title READ title NOTIFY changed FINAL)
  /// "116 marks · 13 dry".
  Q_PROPERTY(QString facts READ facts NOTIFY changed FINAL)
  /// The unit of both axes, "m".
  Q_PROPERTY(QString unit READ unit NOTIFY changed FINAL)
  Q_PROPERTY(QList<mov::app::HwmStatistic> statistics READ statistics NOTIFY
                 changed FINAL)
  /// Why there is no regression; empty where there is one.
  Q_PROPERTY(QString problem READ problem NOTIFY changed FINAL)
  /// The names of the axes, and of what the classes are of.
  Q_PROPERTY(QString observedName READ observedName CONSTANT FINAL)
  Q_PROPERTY(QString modeledName READ modeledName CONSTANT FINAL)
  Q_PROPERTY(QString differenceName READ differenceName CONSTANT FINAL)
  Q_PROPERTY(mov::app::HwmPlotKeys keys READ keys NOTIFY changed FINAL)
  Q_PROPERTY(mov::app::HwmPlotLines lines READ lines NOTIFY changed FINAL)
  Q_PROPERTY(
      QList<mov::app::HwmLegendRow> legend READ legend NOTIFY changed FINAL)
  /// For a screen reader: what the plot shows in one sentence.
  Q_PROPERTY(QString description READ description NOTIFY changed FINAL)
  /// The regression goes through zero.
  Q_PROPERTY(bool throughZero READ throughZero WRITE setThroughZero NOTIFY
                 changed FINAL)
  /// How many standard deviations the band has on either side, 1 to 3; 0 for
  /// no band.
  Q_PROPERTY(int band READ band WRITE setBand NOTIFY changed FINAL)
  /// The mark pointed at, here or on the map, if it is one of these.
  Q_PROPERTY(
      mov::app::HwmPlotMark pointed READ pointed NOTIFY marksChanged FINAL)
  /// The selected mark, if it is one of these.
  Q_PROPERTY(mov::app::HwmPlotMark chosen READ chosen NOTIFY marksChanged FINAL)
  /// The plot points at a mark, and the keys led there.
  Q_PROPERTY(bool walking READ walking NOTIFY marksChanged FINAL)
  /// The Details card's drawing, and the expanded one.
  Q_PROPERTY(mov::app::HwmPlotSurface* card READ card CONSTANT FINAL)
  Q_PROPERTY(mov::app::HwmPlotSurface* expanded READ expanded CONSTANT FINAL)

 public:
  /// Where a key leads: view::PlotStep, for QML.
  enum class Step : quint8 { Left, Right, Down, Up, First, Last };
  Q_ENUM(Step)

  /// How long the keyboard rests before announced(): long enough that a held
  /// key's steps are not read out one by one.
  static constexpr std::chrono::milliseconds announce_time{150};

  /// The references must outlive the panel.
  HwmPlotPanel(ProjectLayerListModel& layers, Selection& selection,
               Hover& hover, TimerSource& timers, QObject* parent = nullptr);
  HwmPlotPanel(const HwmPlotPanel&) = delete;
  HwmPlotPanel& operator=(const HwmPlotPanel&) = delete;
  HwmPlotPanel(HwmPlotPanel&&) = delete;
  HwmPlotPanel& operator=(HwmPlotPanel&&) = delete;
  ~HwmPlotPanel() override;

  /// Plots `layer`; nothing for one that is not there or has no marks.
  Q_INVOKABLE void open(const mov::app::LayerKey& layer);
  /// Plots the layer of the selected mark; nothing without one.
  Q_INVOKABLE void openSelected();
  /// Plots nothing any more; the selection stays.
  Q_INVOKABLE void close();

  /// Points at the mark that `surface` has at (`x`, `y`), in its pixels, or at
  /// none.
  Q_INVOKABLE void pointAt(const mov::app::HwmPlotSurface* surface, double x,
                           double y);
  /// Points at the mark that `step` leads to: from the one that the plot points
  /// at, else from the selected one.
  Q_INVOKABLE void step(mov::app::HwmPlotPanel::Step step);
  /// The plot points at none; whether it pointed at one.
  Q_INVOKABLE bool stopPointing();
  /// Selects the mark that the plot points at: the map flies to it, its card
  /// shows, and the plot closes. Whether there was one.
  Q_INVOKABLE bool choosePointed();

  [[nodiscard]] bool active() const noexcept { return layer_.has_value(); }
  [[nodiscard]] LayerKey layer() const noexcept {
    return layer_ ? LayerKey{*layer_} : LayerKey{};
  }
  [[nodiscard]] QString title() const { return shown_.title; }
  [[nodiscard]] QString facts() const { return shown_.facts; }
  [[nodiscard]] QString unit() const { return shown_.unit; }
  [[nodiscard]] QList<HwmStatistic> statistics() const {
    return shown_.statistics;
  }
  [[nodiscard]] QString problem() const { return shown_.problem; }
  [[nodiscard]] static QString observedName() {
    return hwm_plot_keys::observed();
  }
  [[nodiscard]] static QString modeledName() {
    return hwm_plot_keys::modeled();
  }
  [[nodiscard]] static QString differenceName() {
    return hwm_plot_keys::difference();
  }
  [[nodiscard]] HwmPlotKeys keys() const { return shown_.keys; }
  [[nodiscard]] HwmPlotLines lines() const { return shown_.lines; }
  [[nodiscard]] QList<HwmLegendRow> legend() const { return shown_.legend; }
  [[nodiscard]] QString description() const { return shown_.description; }
  [[nodiscard]] bool throughZero() const noexcept;
  void setThroughZero(bool through_zero);
  [[nodiscard]] int band() const noexcept;
  void setBand(int deviations);
  [[nodiscard]] HwmPlotMark pointed() const { return pointed_; }
  [[nodiscard]] HwmPlotMark chosen() const { return chosen_; }
  [[nodiscard]] bool walking() const noexcept { return walking_; }
  /// All of these texts and lines, for an image.
  [[nodiscard]] const HwmPlotShown& shown() const& noexcept { return shown_; }
  [[nodiscard]] const HwmPlotShown& shown() const&& = delete;
  /// What the surfaces draw; nullopt without a plot or a wet mark.
  [[nodiscard]] const std::optional<HwmPlotContent>& content() const& noexcept {
    return content_;
  }
  [[nodiscard]] const std::optional<HwmPlotContent>& content() const&& = delete;
  [[nodiscard]] HwmPlotSurface* card() noexcept { return &card_; }
  [[nodiscard]] HwmPlotSurface* expanded() noexcept { return &expanded_; }

 Q_SIGNALS:
  void activeChanged();
  /// Any of the texts, the lines, the legend or the settings.
  void changed();
  /// pointed(), chosen() or walking() is another, or a mark is told otherwise.
  void marksChanged();
  /// The keys have rested for announce_time on the mark that they led to:
  /// `text` for a screen reader.
  void announced(const QString& text);

 private:
  void plot(std::optional<view::LayerId> layer);
  /// Null without one.
  [[nodiscard]] const HwmLayer* plotted_layer() const noexcept;
  /// What of `layer` is told and drawn of `plot`.
  [[nodiscard]] HwmPlotShown shown_of(const HwmLayer& layer,
                                      const view::HwmPlot& plot) const;
  /// The mark of the plotted layer that `what` is; nullopt for any other.
  [[nodiscard]] std::optional<std::uint32_t> mark_of(
      const std::optional<view::Selected>& what) const;
  /// The mark that the plot itself points at.
  [[nodiscard]] std::optional<std::uint32_t> own_mark() const;
  /// What the plot tells of `what`; not shown() unless it is a mark in it.
  [[nodiscard]] HwmPlotMark described(
      const std::optional<view::Selected>& what) const;
  void point(std::optional<std::uint32_t> mark, bool by_keys);
  void set(const view::HwmPlotSettings& settings);
  void update();
  void update_marks();
  void announce();

  ProjectLayerListModel& layers_;
  Selection& selection_;
  Hover& hover_;
  std::optional<view::LayerId> layer_;
  std::optional<HwmPlotContent> content_;
  HwmPlotShown shown_;
  HwmPlotMark pointed_;
  HwmPlotMark chosen_;
  bool walking_ = false;
  HwmPlotSurface card_;
  HwmPlotSurface expanded_;
  std::unique_ptr<Timer> keys_rest_;
};

}  // namespace mov::app

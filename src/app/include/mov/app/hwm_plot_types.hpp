// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QList>
#include <QObject>
#include <QPointF>
#include <QString>

#include "mov/app/hwm_legend.hpp"

/// The parts of a scatter plot of high-water marks as QML draws them. A place
/// is in shares of the plot's side, from its upper left corner, down; so it is
/// the same in the Details card and expanded.
namespace mov::app {

/// A labeled value of both axes. Registered for QML by ui as `hwmPlotTick`.
struct HwmPlotTick {
  Q_GADGET
  /// Its distance from the plot's lower left corner, along either axis.
  Q_PROPERTY(double share MEMBER share FINAL)
  Q_PROPERTY(QString text MEMBER text FINAL)

 public:
  double share = 0.0;
  QString text;

  friend bool operator==(const HwmPlotTick&, const HwmPlotTick&) = default;
};

/// What lies under the discs. Registered for QML by ui as `hwmPlotLines`.
struct HwmPlotLines {
  Q_GADGET
  /// There are axes, which it takes a wet mark to have.
  Q_PROPERTY(bool plotted MEMBER plotted FINAL)
  Q_PROPERTY(QList<mov::app::HwmPlotTick> ticks MEMBER ticks FINAL)
  /// Where modeled and observed are equal, from end to end.
  Q_PROPERTY(QList<QPointF> agreement MEMBER agreement FINAL)
  /// The regression, from end to end; empty without one in the plot.
  Q_PROPERTY(QList<QPointF> regression MEMBER regression FINAL)
  /// The outline of the band around the average error; empty without one.
  Q_PROPERTY(QList<QPointF> band MEMBER band FINAL)
  /// The band's limits, each from end to end; empty for one out of the plot.
  Q_PROPERTY(QList<QPointF> bandUpper MEMBER band_upper FINAL)
  Q_PROPERTY(QList<QPointF> bandLower MEMBER band_lower FINAL)

 public:
  bool plotted = false;
  QList<HwmPlotTick> ticks;
  QList<QPointF> agreement;
  QList<QPointF> regression;
  QList<QPointF> band;
  QList<QPointF> band_upper;
  QList<QPointF> band_lower;

  friend bool operator==(const HwmPlotLines&, const HwmPlotLines&) = default;
};

/// One mark in the plot: the one pointed at, or the selected one. Registered
/// for QML by ui as `hwmPlotMark`.
struct HwmPlotMark {
  Q_GADGET
  /// There is such a mark, and it is in the plot: it is not dry.
  Q_PROPERTY(bool shown MEMBER shown FINAL)
  Q_PROPERTY(QPointF at MEMBER at FINAL)
  Q_PROPERTY(mov::app::HwmClass hwmClass MEMBER hwm_class FINAL)
  /// "Mark 20".
  Q_PROPERTY(QString name MEMBER name FINAL)
  /// "2.84 m", "2.27 m" and "−0.57 m".
  Q_PROPERTY(QString observed MEMBER observed FINAL)
  Q_PROPERTY(QString modeled MEMBER modeled FINAL)
  Q_PROPERTY(QString error MEMBER error FINAL)

 public:
  bool shown = false;
  QPointF at;
  HwmClass hwm_class;
  QString name;
  QString observed;
  QString modeled;
  QString error;

  friend bool operator==(const HwmPlotMark&, const HwmPlotMark&) = default;
};

/// The discs of one class. Registered for QML by ui as `hwmPlotDiscs`.
struct HwmPlotDiscs {
  Q_GADGET
  Q_PROPERTY(mov::app::HwmClass hwmClass MEMBER hwm_class FINAL)
  /// In pixels of the plot, from its upper left corner.
  Q_PROPERTY(QList<QPointF> centers MEMBER centers FINAL)

 public:
  HwmClass hwm_class;
  QList<QPointF> centers;

  friend bool operator==(const HwmPlotDiscs&, const HwmPlotDiscs&) = default;
};

}  // namespace mov::app

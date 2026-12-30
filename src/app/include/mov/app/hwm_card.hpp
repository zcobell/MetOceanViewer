// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QObject>
#include <QString>

#include "mov/app/hwm_legend.hpp"

namespace mov::app {

class ProjectLayerListModel;
class Selection;

/// The selected high-water mark, as its card tells it: what was observed and
/// what the model has there, in the display units, and the class of its error.
/// It follows the selection, the layer's classes and the units.
///
/// Registered for QML by ui as the uncreatable type `HwmCard`. GUI thread.
/// Not final: QML's registration derives from it.
class HwmCard : public QObject {
  Q_OBJECT
  /// A mark is selected. Without one every text is empty.
  Q_PROPERTY(bool active READ active NOTIFY changed FINAL)
  /// "Mark 74 of ivan_marks.csv": its place in the file, which has no names.
  Q_PROPERTY(QString title READ title NOTIFY changed FINAL)
  /// "30.475° N, 87.170° W".
  Q_PROPERTY(QString position READ position NOTIFY changed FINAL)
  Q_PROPERTY(mov::app::HwmClass hwmClass READ hwmClass NOTIFY changed FINAL)
  /// Modeled less observed, "+0.55 m"; empty where the model is dry.
  Q_PROPERTY(QString error READ error NOTIFY changed FINAL)
  /// The limits of its class, "0.5 to 1.0 m"; "dry in the model".
  Q_PROPERTY(QString range READ range NOTIFY changed FINAL)
  Q_PROPERTY(QString observed READ observed NOTIFY changed FINAL)
  /// Empty where the model is dry.
  Q_PROPERTY(QString modeled READ modeled NOTIFY changed FINAL)
  Q_PROPERTY(QString ground READ ground NOTIFY changed FINAL)
  /// How high the observed water stood over the ground; empty where the ground
  /// is above it.
  Q_PROPERTY(QString depth READ depth NOTIFY changed FINAL)

 public:
  /// Both must outlive the card.
  HwmCard(const ProjectLayerListModel& layers, const Selection& selection,
          QObject* parent = nullptr);
  HwmCard(const HwmCard&) = delete;
  HwmCard& operator=(const HwmCard&) = delete;
  HwmCard(HwmCard&&) = delete;
  HwmCard& operator=(HwmCard&&) = delete;
  ~HwmCard() override;

  [[nodiscard]] bool active() const noexcept { return texts_.active; }
  [[nodiscard]] QString title() const { return texts_.title; }
  [[nodiscard]] QString position() const { return texts_.position; }
  [[nodiscard]] HwmClass hwmClass() const noexcept { return texts_.hwm_class; }
  [[nodiscard]] QString error() const { return texts_.error; }
  [[nodiscard]] QString range() const { return texts_.range; }
  [[nodiscard]] QString observed() const { return texts_.observed; }
  [[nodiscard]] QString modeled() const { return texts_.modeled; }
  [[nodiscard]] QString ground() const { return texts_.ground; }
  [[nodiscard]] QString depth() const { return texts_.depth; }

 Q_SIGNALS:
  /// Any of the above.
  void changed();

 private:
  struct Texts {
    bool active = false;
    QString title;
    QString position;
    HwmClass hwm_class;
    QString error;
    QString range;
    QString observed;
    QString modeled;
    QString ground;
    QString depth;
    friend bool operator==(const Texts&, const Texts&) = default;
  };

  [[nodiscard]] Texts texts() const;
  void update();

  const ProjectLayerListModel& layers_;
  const Selection& selection_;
  Texts texts_;
};

}  // namespace mov::app

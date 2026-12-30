// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QObject>
#include <QStringList>

#include "mov/view/add_form.hpp"

namespace mov::app {

class SelectedFile;

/// What Add data's pane asks of a file of high-water marks
/// (docs/phase6-design.md §2.1): view::MarksForm, for QML.
///
/// Registered for QML by ui as the uncreatable type `MarksOptions`. GUI thread.
/// Not final: QML's registration derives from it.
class MarksOptions : public QObject {
  Q_OBJECT
  /// The selected file asks this. The rest means something only then.
  Q_PROPERTY(bool active READ active NOTIFY changed FINAL)
  /// The units the heights can be in, by their symbols, and the one chosen.
  Q_PROPERTY(QStringList unitNames READ unitNames CONSTANT FINAL)
  Q_PROPERTY(int unitIndex READ unitIndex NOTIFY changed FINAL)

 public:
  /// `selected` must outlive the object.
  explicit MarksOptions(SelectedFile& selected, QObject* parent = nullptr);
  MarksOptions(const MarksOptions&) = delete;
  MarksOptions& operator=(const MarksOptions&) = delete;
  MarksOptions(MarksOptions&&) = delete;
  MarksOptions& operator=(MarksOptions&&) = delete;
  ~MarksOptions() override;

  /// Row `row` of unitNames.
  Q_INVOKABLE void chooseUnit(int row);

  [[nodiscard]] bool active() const { return form() != nullptr; }
  [[nodiscard]] static QStringList unitNames();
  [[nodiscard]] int unitIndex() const;

 Q_SIGNALS:
  void changed();

 private:
  [[nodiscard]] const view::MarksForm* form() const;

  SelectedFile& selected_;
};

}  // namespace mov::app

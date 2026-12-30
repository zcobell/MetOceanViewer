// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QObject>
#include <QStringList>

#include "mov/app/mark_breaks.hpp"
#include "mov/view/add_form.hpp"

namespace mov::app {

class SelectedFile;
class SettingsStore;

/// What Add data's pane asks of a file of high-water marks: view::MarksForm,
/// for QML. The form is the file's, with the limits as they are typed; this
/// shows it, and hands back what the user changes.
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
  /// The limits of the classes that the layer starts with, in that unit.
  /// Another unit enters those of new layers in it.
  Q_PROPERTY(mov::app::MarkBreaks* limits READ limits CONSTANT FINAL)

 public:
  /// Each must outlive the object.
  MarksOptions(SelectedFile& selected, const SettingsStore& settings,
               QObject* parent = nullptr);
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
  [[nodiscard]] MarkBreaks* limits() noexcept { return &limits_; }

 Q_SIGNALS:
  void changed();

 private:
  [[nodiscard]] const view::MarksForm* form() const;
  /// Another file is selected, or its form changed.
  void show();
  /// The user changed the limits.
  void keep_limits();

  SelectedFile& selected_;
  const SettingsStore& settings_;
  MarkBreaks limits_;
};

}  // namespace mov::app

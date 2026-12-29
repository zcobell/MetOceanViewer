// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QObject>
#include <QStringList>
#include <cstdint>
#include <optional>

#include "mov/app/mark_breaks.hpp"
#include "mov/core/hwm.hpp"
#include "mov/view/add_form.hpp"

namespace mov::app {

class SelectedFile;
class SettingsStore;

/// What Add data's pane asks of a file of high-water marks
/// (docs/phase6-design.md §2.1): view::MarksForm, for QML. The limits are kept
/// as they are typed; the form has the classes they make.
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
  /// What the limits were filled for.
  struct Shown {
    std::uint64_t file;
    core::MarkUnit unit;
    friend bool operator==(const Shown&, const Shown&) = default;
  };

  [[nodiscard]] const view::MarksForm* form() const;
  /// The classes of new layers whose file is in `unit`.
  [[nodiscard]] core::ErrorClasses of_new_layers(core::MarkUnit unit) const;
  /// Fills the limits if the file or its unit is another. Text that cannot be
  /// right is not kept for a file that the user leaves: it has the classes of
  /// new layers when they come back.
  void show_limits();
  /// Gives the file the classes that the limits have.
  void keep_classes();

  SelectedFile& selected_;
  const SettingsStore& settings_;
  MarkBreaks limits_;
  std::optional<Shown> shown_;
};

}  // namespace mov::app

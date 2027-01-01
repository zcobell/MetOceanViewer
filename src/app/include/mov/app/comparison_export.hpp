// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QObject>
#include <QUrl>

namespace mov::app {

class ComparisonCard;
class FileSaver;

/// What can be saved of the comparison of runs with a gauge: its statistics, as
/// a CSV (io::write_skill_csv). FileSaver saves it.
///
/// Registered for QML by ui as the uncreatable type `ComparisonExport`. GUI
/// thread. Not final: QML's registration derives from it.
class ComparisonExport : public QObject {
  Q_OBJECT

 public:
  /// Each must outlive the object.
  struct Services {
    const ComparisonCard& card;
    FileSaver& saver;
  };
  explicit ComparisonExport(const Services& services,
                            QObject* parent = nullptr);

  /// The numbers that the card shows, with all their digits: those of the
  /// window, or at the same times, where the card has them so. Empty, with
  /// nothing taken, where it has none, and unless the saver is idle.
  [[nodiscard]] Q_INVOKABLE QUrl proposeStatistics();

 private:
  Services services_;
};

}  // namespace mov::app

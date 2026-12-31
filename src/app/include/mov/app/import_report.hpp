// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QString>
#include <QStringList>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace mov::app {

/// What a session of MetOceanViewer 4 has that the layers of its files do not,
/// or not as it was, in a line each. A session has up to 10,000 rows, and each
/// can have a fault: the first lines are kept, and the rest are counted.
class ImportReport {
 public:
  static constexpr qsizetype most_lines = 100;

  /// What can turn out of a file as it is looked at. A file that is opened
  /// again is not told again.
  enum class OfFile : std::uint8_t {
    kind,
    start,
    station_file,
    lost_calibration,
    near_factor,
  };

  /// Something of a layer is lost, or its data are not what the session says:
  /// the user has to see it.
  void warn(const QString& line);
  /// The same of file `file` (AddFile::key), once; whether this was the time.
  bool warn(std::uint64_t file, OfFile what, const QString& line);
  /// What is so for nearly every session, once in the same way. It opens no
  /// dialog.
  bool note(const QString& line);
  /// The user saw what there is: from now on only what comes is told.
  void seen();

  /// All of them, those not kept too.
  [[nodiscard]] std::size_t warning_count() const noexcept {
    return warning_count_;
  }
  [[nodiscard]] const QStringList& notes() const noexcept { return notes_; }
  /// The warnings, then the notes, a line each.
  [[nodiscard]] QString text() const;

 private:
  QStringList warnings_;
  std::size_t warning_count_ = 0;
  QStringList notes_;
  /// Of which file what was told, sorted. Not a std::set: Microsoft's can
  /// throw as it moves, which the result of a worker must not.
  std::vector<std::pair<std::uint64_t, OfFile>> told_;
};

}  // namespace mov::app

// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include "mov/view/run_answers.hpp"
#include "mov/view/run_form.hpp"

namespace mov::view {

/// What the user answered of the runs whose files are added: the one place that
/// gives it to other files. What was entered while Add data's dialog is open is
/// the run's, and goes to the files that come while sharing is on. What a file
/// was added with is remembered beyond that, and only proposed.
class RunSharing {
 public:
  /// "Use the grid, datum and start for the other files too"; on at first.
  [[nodiscard]] bool on() const noexcept { return on_; }
  void set_on(bool on) noexcept { on_ = on; }

  /// The user entered something in `form`, or let its answers be shared. While
  /// sharing is off, this is nobody else's.
  void entered(const RunForm& form);
  /// A file is read with the answers of `form`.
  void added(const RunForm& form);
  /// The dialog closed: what comes next is another run.
  void closed();

  /// What the form of a file that comes starts with. Never a start: that is not
  /// carried to another run.
  [[nodiscard]] RunAnswers proposed() const;
  /// `form`, of a file of the run that comes, with what was entered; as it is
  /// while sharing is off.
  [[nodiscard]] RunForm shared_with(const RunForm& form) const;

 private:
  bool on_ = true;
  /// Blank where nothing was given.
  RunAnswers entered_;
  RunAnswers remembered_;
};

}  // namespace mov::view

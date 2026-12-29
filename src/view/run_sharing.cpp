// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/run_sharing.hpp"

#include <utility>

#include "mov/view/run_answers.hpp"
#include "mov/view/run_form.hpp"

namespace mov::view {

void RunSharing::entered(const RunForm& form) {
  if (on_) {
    entered_ =
        with_given(std::move(entered_), given_in(form), AnsweredBy::user);
  }
}

void RunSharing::added(const RunForm& form) {
  remembered_ =
      with_given(std::move(remembered_), given_in(form), AnsweredBy::user);
}

void RunSharing::closed() {
  on_ = true;
  entered_ = {};
}

RunAnswers RunSharing::proposed() const {
  RunAnswers answers =
      with_given(first_answers(), remembered_, AnsweredBy::remembered);
  answers.start = first_answers().start;
  return answers;
}

RunForm RunSharing::shared_with(RunForm form) const {
  return on_ ? with_answers_of(std::move(form), entered_) : form;
}

}  // namespace mov::view

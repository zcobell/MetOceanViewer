// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/selection.hpp"

#include <optional>

#include "mov/view/station_ref.hpp"

namespace mov::app {

Selection::~Selection() = default;

void Selection::select(const view::StationRef& ref) {
  if (current_ == ref) {
    return;
  }
  current_ = ref;
  Q_EMIT changed();
}

void Selection::clear() {
  if (not current_) {
    return;
  }
  current_.reset();
  Q_EMIT changed();
}

}  // namespace mov::app

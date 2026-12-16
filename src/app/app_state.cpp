// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/app_state.hpp"

namespace mov::app {

AppState::AppState(AppStateServices services) {
  // No view-model yet: each one built here takes its references from
  // `services`.
  static_cast<void>(services);
}

AppState::~AppState() = default;

}  // namespace mov::app

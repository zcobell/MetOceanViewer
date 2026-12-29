// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QString>
#include <cstddef>

#include "mov/view/run_form.hpp"

/// The outputs of a run in words.
namespace mov::app::run_words {

/// "1 station", "1,200 stations".
[[nodiscard]] QString stations(std::size_t count);
/// What the file of `form` holds: "112 stations · 337 times, 30 min apart".
[[nodiscard]] QString facts(const view::RunForm& form);

}  // namespace mov::app::run_words

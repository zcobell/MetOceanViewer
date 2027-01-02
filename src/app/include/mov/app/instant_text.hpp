// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QString>
#include <QTimeZone>
#include <cstdint>
#include <expected>

#include "mov/core/time.hpp"

/// A date with a time as the fields for one show it and read it, in a zone.
namespace mov::app {

/// Why a field's text gives no instant.
enum class InstantProblem : std::uint8_t {
  not_a_time,
  skipped,  ///< the clocks skip it: the hour lost in spring
};

/// The instant that `text` names in `zone` (view::parse_civil_time). Of a time
/// that comes twice, the hour repeated in autumn, it is the first.
[[nodiscard]] std::expected<core::Time, InstantProblem> read_instant(
    const QString& text, const QTimeZone& zone);
[[nodiscard]] QString problem_text(InstantProblem problem);

/// "Dec 19, 2026 21:12", which read_instant takes, to the minute.
[[nodiscard]] QString instant_text(core::Time at, const QTimeZone& zone);

}  // namespace mov::app

// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <optional>
#include <span>

#include "mov/core/time.hpp"

/// The keyboard's steps of the crosshair along a series' samples
/// (docs/chart-design.md sections 5.4 and 5.7), as times: a time stays
/// meaningful when the series it was taken from is replaced, as an index
/// does not. `times` increase strictly and count every sample, Missing and
/// Dry ones too, so the keyboard can stop on them.
namespace mov::view {

/// The sample nearest `at`, the earlier on a tie; nullopt without samples.
[[nodiscard]] std::optional<core::Time> nearest_sample(
    std::span<const core::Time> times, core::Time at) noexcept;

/// The sample `count` samples after `from` (before it when negative),
/// stopping at the first and last. `from` need not be a sample: the first
/// step goes to the next one that way. Zero gives nearest_sample. nullopt
/// without samples.
[[nodiscard]] std::optional<core::Time> step_samples(
    std::span<const core::Time> times, core::Time from, int count) noexcept;

/// The sample nearest `from + by`, but at least one sample from `from` in
/// by's direction, so a step shorter than the series' own still moves; it
/// stops at the first and last sample. nullopt without samples.
[[nodiscard]] std::optional<core::Time> step_duration(
    std::span<const core::Time> times, core::Time from,
    core::Time::duration by) noexcept;

}  // namespace mov::view

// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QLocale>
#include <optional>

#include "mov/view/country.hpp"

namespace mov::app {

/// The country of `locale` (decision 113: the home country, first in the
/// Data tab), or nullopt when it names none: the C locale, or a region
/// such as "World" that has no two-letter code.
[[nodiscard]] std::optional<view::CountryCode> locale_country(
    const QLocale& locale);

}  // namespace mov::app

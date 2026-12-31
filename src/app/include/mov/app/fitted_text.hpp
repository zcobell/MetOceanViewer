// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QSizeF>
#include <QString>
#include <functional>

#include "mov/app/chart_picture.hpp"

namespace mov::app {

/// `text` and `end`, or as much of the text's start as fits in `room` with "…"
/// and `end` after it, by `text_size` (PictureInputs::text_size). A file can
/// name its stations at any length, and its units: an end without room is cut
/// as the text is.
[[nodiscard]] QString fitted_text(
    const std::function<QSizeF(const QString&, PictureFont)>& text_size,
    const QString& text, PictureFont font, double room,
    const QString& end = {});

}  // namespace mov::app

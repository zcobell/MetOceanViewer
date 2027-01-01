// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/ui/chart/disc_look.hpp"

#include <QtCore/QtTypes>
#include <optional>

#include "mov/app/hwm_legend.hpp"

namespace mov::ui {

std::optional<DiscLook> look_of(const app::HwmClass& of,
                                const DiscStyle& style) {
  const qsizetype ramp = of.ramp();
  if (ramp < 0 or ramp >= style.fills.size()) {
    return std::nullopt;
  }
  return DiscLook{.radius = style.radius * of.share(),
                  .edge_width = style.edge_width,
                  .fill = style.fills[ramp],
                  .edge = style.edge};
}

}  // namespace mov::ui

// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/hover.hpp"

#include <QObject>
#include <optional>

#include "mov/app/map_pointer.hpp"
#include "mov/view/hwm_ref.hpp"

namespace mov::app {

Hover::Hover(const MapPointer& pointer, QObject* parent) : QObject{parent} {
  QObject::connect(&pointer, &MapPointer::hoveredChanged, this,
                   [this, &pointer] { point(By::map, pointer.hovered()); });
}

Hover::~Hover() = default;

void Hover::point(By by, const std::optional<view::Selected>& what) {
  const std::optional<view::Selected> before = current();
  (by == By::map ? on_map_ : in_plot_) = what;
  if (what) {
    last_ = by;
  }
  if (current() != before) {
    Q_EMIT changed();
  }
}

const std::optional<view::Selected>& Hover::current() const noexcept {
  const By other = last_ == By::map ? By::plot : By::map;
  return pointed_by(last_) ? pointed_by(last_) : pointed_by(other);
}

}  // namespace mov::app

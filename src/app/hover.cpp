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
  if (not what and by_ != by) {
    return;
  }
  by_ = by;
  if (current_ != what) {
    current_ = what;
    Q_EMIT changed();
  }
}

}  // namespace mov::app

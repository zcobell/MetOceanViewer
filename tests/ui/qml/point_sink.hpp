// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QtQmlIntegration/qqmlintegration.h>

#include <QObject>
#include <vector>

#include "mov/app/geo_point.hpp"

namespace mov::test {

/// Takes positions from QML as an app view-model will: a Q_INVOKABLE with a
/// mov::app::GeoPoint parameter, called with a JavaScript object, as the
/// map's TapHandler calls mapPointer.tapAt(point) (docs/gui-design.md §4.1).
/// For ForeignTypesProbe.qml. Not final: QML's registration derives from it.
class PointSink : public QObject {
  Q_OBJECT
  QML_ELEMENT
  QML_UNCREATABLE("Made by the test")

 public:
  Q_INVOKABLE void tapAt(const mov::app::GeoPoint& point) {
    taps_.push_back(point);
  }

  [[nodiscard]] const std::vector<mov::app::GeoPoint>& taps() const noexcept {
    return taps_;
  }

 private:
  std::vector<mov::app::GeoPoint> taps_;
};

}  // namespace mov::test

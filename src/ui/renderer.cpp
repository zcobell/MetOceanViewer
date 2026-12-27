// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/ui/renderer.hpp"

#include <rhi/qrhi.h>

#include <QMetaObject>
#include <QObject>
#include <QQuickWindow>
#include <Qt>

#include "mov/view/frosting.hpp"

namespace mov::ui {

namespace {

[[nodiscard]] view::RhiDeviceType to_device_type(
    QRhiDriverInfo::DeviceType type) noexcept {
  switch (type) {
    case QRhiDriverInfo::IntegratedDevice:
      return view::RhiDeviceType::integrated;
    case QRhiDriverInfo::DiscreteDevice:
      return view::RhiDeviceType::discrete;
    case QRhiDriverInfo::ExternalDevice:
      return view::RhiDeviceType::external;
    case QRhiDriverInfo::VirtualDevice:
      return view::RhiDeviceType::virtual_device;
    case QRhiDriverInfo::CpuDevice:
      return view::RhiDeviceType::cpu;
    case QRhiDriverInfo::UnknownDevice:
      break;
  }
  return view::RhiDeviceType::unknown;
}

}  // namespace

view::RendererFacts renderer_facts(const QQuickWindow& window) {
  const QRhi* const rhi = window.rhi();
  if (rhi == nullptr) {
    return view::SoftwareAdaptation{};
  }
  const QRhiDriverInfo info = rhi->driverInfo();
  return view::RhiDevice{.type = to_device_type(info.deviceType),
                         .name = info.deviceName.toStdString()};
}

void tell_renderer(QQuickWindow& window) {
  // From the render thread under the threaded render loop: read there, told
  // here.
  QObject::connect(
      &window, &QQuickWindow::sceneGraphInitialized, &window,
      [&window] {
        const bool gpu = view::renders_on_gpu(renderer_facts(window));
        QMetaObject::invokeMethod(
            &window,
            [&window, gpu] { window.setProperty("rendersOnGpu", gpu); },
            Qt::QueuedConnection);
      },
      Qt::DirectConnection);
  // The platform may have exposed the window, and so set the scene graph up, as
  // it was shown.
  if (window.isSceneGraphInitialized()) {
    window.setProperty("rendersOnGpu",
                       view::renders_on_gpu(renderer_facts(window)));
  }
}

}  // namespace mov::ui

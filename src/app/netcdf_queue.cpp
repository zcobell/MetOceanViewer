// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/netcdf_queue.hpp"

#include <QString>
#include <filesystem>
#include <utility>

#include "mov/core/stop_token.hpp"
#include "mov/io/file_type.hpp"
#include "mov/io/read_limits.hpp"
#include "mov/providers/serial_queue.hpp"

namespace mov::app {

NetcdfQueue::NetcdfQueue()
    : queue_{providers::SerialQueue::OnDestroy::cancel,
             QStringLiteral("mov.netcdf")} {}

providers::Posted<QueuedRead<io::FileDetection>> NetcdfQueue::detect(
    std::filesystem::path file, io::ReadLimits limits) {
  return post<io::FileDetection>(
      providers::SerialQueue::Priority::high,
      [file = std::move(file), limits](const core::StopToken& /*stop*/) {
        return io::detect_file(file, limits);
      });
}

}  // namespace mov::app

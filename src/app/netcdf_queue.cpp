// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/netcdf_queue.hpp"

#include <QString>
#include <chrono>
#include <expected>
#include <filesystem>
#include <memory>
#include <utility>

#include "mov/app/write_error.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/stop_token.hpp"
#include "mov/io/error.hpp"
#include "mov/io/file_type.hpp"
#include "mov/io/file_written.hpp"
#include "mov/io/read_limits.hpp"
#include "mov/io/station_netcdf.hpp"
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

providers::Posted<Written> NetcdfQueue::write(
    std::shared_ptr<const core::StationTable> table,
    io::StationNcWriteOptions options, std::filesystem::path file,
    std::chrono::sys_seconds now, core::StopToken stop) {
  return post<io::FileWritten>(
      providers::SerialQueue::Priority::normal,
      [table = std::move(table), options = std::move(options),
       file = std::move(file), now,
       stop = std::move(stop)](const core::StopToken& task_stop)
          -> std::expected<io::FileWritten, io::Error> {
        const core::StopToken either{[&stop, &task_stop] {
          return stop.stop_requested() or task_stop.stop_requested();
        }};
        if (either.stop_requested()) {
          return std::unexpected{io::Error{io::Cancelled{}}};
        }
        return io::write_station_netcdf(file, *table, options, now, either);
      });
}

}  // namespace mov::app

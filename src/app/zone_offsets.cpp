// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/zone_offsets.hpp"

namespace mov::app {

view::ZoneOffsets zone_offsets(const QTimeZone&, core::TimeRange) {
  return view::ZoneOffsets::utc();
}
std::string offset_name(std::chrono::seconds) { return {}; }

}  // namespace mov::app

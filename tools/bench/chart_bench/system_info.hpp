// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QString>

namespace mov::bench {

/// The CPU's model name: sysctl machdep.cpu.brand_string on macOS, the
/// registry's ProcessorNameString on Windows, /proc/cpuinfo's "model name"
/// on Linux. Empty if the system does not say (the README asks for it).
[[nodiscard]] QString cpu_model();

}  // namespace mov::bench

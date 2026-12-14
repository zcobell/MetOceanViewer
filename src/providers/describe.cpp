// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/providers/describe.hpp"

#include <string>

#include "mov/providers/api_key.hpp"

namespace mov::providers {

std::string describe(const ApiKey& /*key*/) { return "<redacted>"; }

}  // namespace mov::providers

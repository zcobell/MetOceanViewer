// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <string_view>

namespace mov::io {

/// Version string of the linked netCDF-C library (nc_inq_libvers); a static
/// string owned by the library.
[[nodiscard]] std::string_view netcdf_library_version() noexcept;

namespace nc {

/// What netCDF-C says a status code means (nc_strerror): a static English
/// string owned by the library ("Unknown Error" for a code it does not
/// know). For the edge that prints an NcError's LibraryStatus; io itself
/// formats no text.
[[nodiscard]] std::string_view status_text(int status) noexcept;

}  // namespace nc

}  // namespace mov::io

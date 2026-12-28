// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The bytes of a file netCDF-C builds in memory: the one place that asks HDF5
// itself. netCDF-C hands out its memory only for a file of nc_create_mem, and
// that one is not the file nc_create writes: 4.9.3 creates it without the
// creation order of its variables (libhdf5/nc4memcb.c, NC4_image_init passes
// H5P_DEFAULT), so a reader lists them by name and nobody can open it to write.
// An NC_DISKLESS file is, byte for byte, the one on disk.

#include <hdf5.h>
#include <netcdf.h>

#include <algorithm>
#include <cstddef>
#include <string>
#include <utility>
#include <vector>

#include "internal.hpp"

namespace mov::io::nc::detail {

namespace {

bool has_name(hid_t file, const std::string& name) {
  // One more than the name, to tell a longer one apart; HDF5 ends it with a
  // NUL of its own.
  std::string found(name.size() + 2, '\0');
  const ssize_t length = H5Fget_name(file, found.data(), found.size());
  return std::cmp_equal(length, name.size()) and found.starts_with(name);
}

}  // namespace

int open_file_image(const std::string& name, std::string& image) {
  const ssize_t open = H5Fget_obj_count(H5F_OBJ_ALL, H5F_OBJ_FILE);
  if (open < 0) {
    return NC_EHDFERR;
  }
  if (open == 0) {
    return NC_EDISKLESS;
  }
  std::vector<hid_t> files(static_cast<std::size_t>(open));
  if (H5Fget_obj_ids(H5F_OBJ_ALL, H5F_OBJ_FILE, files.size(), files.data()) !=
      open) {
    return NC_EHDFERR;
  }
  // Another file open under the same relative name would give its own bytes.
  const auto named = [&name](hid_t id) { return has_name(id, name); };
  if (std::ranges::count_if(files, named) != 1) {
    return NC_EDISKLESS;
  }
  const auto file = std::ranges::find_if(files, named);
  const ssize_t size = H5Fget_file_image(*file, nullptr, 0);
  if (size <= 0) {
    return NC_EHDFERR;
  }
  image.resize(static_cast<std::size_t>(size));
  return H5Fget_file_image(*file, image.data(), image.size()) == size
             ? NC_NOERR
             : NC_EHDFERR;
}

}  // namespace mov::io::nc::detail

// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "legacy_session_fixtures.hpp"

#include <hdf5.h>
#include <hdf5_hl.h>
#include <netcdf.h>

#include <array>
#include <bit>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <ios>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "nc_build.hpp"

namespace mov::test::ncgen {

namespace {

// Defines and writes the variables a session does not leave out.
class SessionWriter {
 public:
  SessionWriter(const std::filesystem::path& path, const SessionNc& session)
      : session_{&session},
        nc_{path},
        rows_{nc_.dim("ntimeseries", session.files.size())},
        one_{nc_.dim("one", 1)} {}

  void row_texts(std::string_view name,
                 const std::vector<std::string>& values) {
    if (left_out(name)) {
      return;
    }
    const std::string var = nc_.var(full(name), NC_STRING, {rows_});
    if (values.empty()) {
      return;
    }
    std::vector<std::string> all = values;
    all.resize(session_->files.size());
    std::vector<bool> is_null(all.size(), false);
    for (std::size_t i = values.size(); i < all.size(); ++i) {
      is_null[i] = true;
    }
    nc_.put_strings(var, all, is_null);
  }
  void row_numbers(std::string_view name, nc_type type,
                   const std::vector<double>& values) {
    if (left_out(name)) {
      return;
    }
    const std::string var = nc_.var(full(name), type, {rows_});
    if (not values.empty()) {
      nc_.put_range(var, 0, values);
    }
  }
  void one_text(std::string_view name, const std::string& value) {
    if (not left_out(name)) {
      nc_.put_strings(nc_.var(full(name), NC_STRING, {one_}), {value});
    }
  }
  void one_number(std::string_view name, nc_type type, double value) {
    if (not left_out(name)) {
      nc_.put1(nc_.var(full(name), type, {one_}), {0}, value);
    }
  }
  void close() { nc_.close(); }

 private:
  [[nodiscard]] static std::string full(std::string_view name) {
    return "timeseries_" + std::string{name};
  }
  [[nodiscard]] bool left_out(std::string_view name) const {
    return session_->without.contains(std::string{name});
  }

  const SessionNc* session_;
  Cdf nc_;
  int rows_;
  int one_;
};

}  // namespace

const std::vector<std::string>& optional_session_variables() {
  static const std::vector<std::string> names{
      "colors",   "names",     "filetype",  "coldstartdate", "stationfile",
      "xshift",   "yshift",    "units",     "checkState",    "epsg",
      "dflowvar", "layer",     "linestyle", "plottitle",     "xlabel",
      "ylabel",   "precision", "startdate", "enddate",       "ymin",
      "ymax",     "autodate",  "autoy"};
  return names;
}

void make_session_nc(const std::filesystem::path& path,
                     const SessionNc& session) {
  SessionWriter out{path, session};
  out.row_texts("filename", session.files);
  out.row_texts("colors", session.colors);
  out.row_texts("names", session.names);
  if (session.kind_words.empty()) {
    out.row_numbers("filetype", NC_INT, session.kinds);
  } else {
    out.row_texts("filetype", session.kind_words);
  }
  out.row_texts("coldstartdate", session.cold_starts);
  out.row_texts("stationfile", session.station_files);
  out.row_numbers("xshift", NC_DOUBLE, session.x_shifts);
  out.row_numbers("yshift", NC_DOUBLE, session.y_shifts);
  out.row_numbers("units", NC_DOUBLE, session.multipliers);
  out.row_numbers("checkState", NC_INT, session.shown);
  out.row_numbers("epsg", NC_INT, session.epsg);
  out.row_texts("dflowvar", session.dflow_variables);
  out.row_numbers("layer", NC_INT, session.layers);
  out.row_numbers("linestyle", NC_INT, session.line_styles);
  out.one_text("plottitle", session.title);
  out.one_text("xlabel", session.x_label);
  out.one_text("ylabel", session.y_label);
  out.one_number("precision", NC_INT, 3);
  out.one_text("startdate", session.first_day);
  out.one_text("enddate", session.last_day);
  out.one_number("ymin", NC_DOUBLE, session.y_min);
  out.one_number("ymax", NC_DOUBLE, session.y_max);
  out.one_number("autodate", NC_INT, session.auto_days);
  out.one_number("autoy", NC_INT, session.auto_y);
  out.close();
}

void make_fixed_width_session_nc(const std::filesystem::path& path,
                                 const SessionNc& session, std::size_t width) {
  SessionNc rest = session;
  rest.without.insert("filename");
  make_session_nc(path, rest);
  std::string bytes;
  for (std::string file : session.files) {
    file.resize(width, '\0');
    bytes += file;
  }
  const hsize_t rows = session.files.size();
  const hid_t file = H5Fopen(path.string().c_str(), H5F_ACC_RDWR, H5P_DEFAULT);
  const hid_t type = H5Tcopy(H5T_C_S1);
  bool ok = file >= 0 and H5Tset_size(type, width) >= 0 and
            H5Tset_strpad(type, H5T_STR_NULLPAD) >= 0;
  const hid_t space = H5Screate_simple(1, &rows, nullptr);
  const hid_t data = H5Dcreate2(file, "timeseries_filename", type, space,
                                H5P_DEFAULT, H5P_DEFAULT, H5P_DEFAULT);
  const hid_t scale = H5Dopen2(file, "ntimeseries", H5P_DEFAULT);
  ok =
      ok and data >= 0 and scale >= 0 and
      H5Dwrite(data, type, H5S_ALL, H5S_ALL, H5P_DEFAULT, bytes.data()) >= 0 and
      H5DSattach_scale(data, scale, 0) >= 0;
  H5Dclose(scale);
  H5Dclose(data);
  H5Sclose(space);
  H5Tclose(type);
  ok = H5Fclose(file) >= 0 and ok;
  if (not ok) {
    throw std::runtime_error{"HDF5 fixture: a string of fixed width"};
  }
}

namespace {

void must_be_ok(int status) {
  if (status != NC_NOERR) {
    throw std::runtime_error{nc_strerror(status)};
  }
}

}  // namespace

void make_chunked_session_nc(const std::filesystem::path& path,
                             std::size_t rows, const SessionChunks& chunks) {
  int nc = 0;
  must_be_ok(nc_create(path.string().c_str(), NC_NETCDF4 | NC_CLOBBER, &nc));
  int dim = 0;
  must_be_ok(nc_def_dim(nc, "ntimeseries", NC_UNLIMITED, &dim));
  const auto define = [&](const char* name, nc_type type) {
    int id = 0;
    must_be_ok(nc_def_var(nc, name, type, 1, &dim, &id));
    const bool is_text = type == NC_STRING;
    must_be_ok(nc_def_var_chunking(nc, id, NC_CHUNKED,
                                   is_text ? &chunks.texts : &chunks.numbers));
    if (not is_text) {
      must_be_ok(nc_def_var_deflate(nc, id, 0, 1, 9));
    }
    return id;
  };
  const std::vector<int> texts{define("timeseries_filename", NC_STRING),
                               define("timeseries_names", NC_STRING)};
  const int shifts = define("timeseries_xshift", NC_DOUBLE);
  const std::size_t start = 0;
  const std::vector<const char*> words(rows, "a.imeds");
  for (const int id : texts) {
    must_be_ok(nc_put_vara_string(
        nc, id, &start, &rows,
        const_cast<
            const char**>(  // NOLINT(cppcoreguidelines-pro-type-const-cast)
            words.data())));
  }
  const std::vector<double> hours(rows, 1.0);
  must_be_ok(nc_put_vara_double(nc, shifts, &start, &rows, hours.data()));
  must_be_ok(nc_close(nc));
}

void make_damaged_session_nc(const std::filesystem::path& path) {
  constexpr double hours = 1234.5678;
  {
    Cdf nc{path};
    const int rows = nc.dim("ntimeseries", 1);
    nc.put_strings(nc.var("timeseries_filename", NC_STRING, {rows}),
                   {"a.imeds"});
    nc.put_strings(nc.var("timeseries_names", NC_STRING, {rows}), {"A"});
    const std::string shift =
        nc.chunked("timeseries_xshift", NC_DOUBLE, {rows}, {1});
    nc.fletcher32(shift);
    nc.put1(shift, {0}, hours);
    nc.close();
  }
  const auto pattern = std::bit_cast<std::array<char, sizeof(double)>>(hours);
  std::fstream file{path, std::ios::in | std::ios::out | std::ios::binary};
  std::ostringstream content;
  content << file.rdbuf();
  const std::string bytes = std::move(content).str();
  const std::size_t at =
      bytes.find(std::string_view{pattern.data(), pattern.size()});
  if (at == std::string::npos) {
    throw std::runtime_error{"the time shift is not in the file as it is"};
  }
  file.seekp(static_cast<std::streamoff>(at));
  file.put(static_cast<char>(bytes[at] ^ 1));
}

}  // namespace mov::test::ncgen

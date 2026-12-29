// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// libFuzzer target: the bytes choose a v4 session file, which is written with
// netCDF-C, and read_legacy_session reads it. As in
// fuzz_station_netcdf_structure, the danger is a well-formed file of another
// structure, so the input is choices and not netCDF bytes: for each variable
// of v4's writer whether it is there, of v4's type and shape, and written; and
// its texts and numbers.
//
// Oracle: no crash or undefined behavior; no allocation above 256 MB; a value
// has a row per element of the dimension and keeps what its header promises
// (check_session); a file of v4's own structure reads, without a warning.
// Input bytes that are all 1 after the first choose such a file.

#include <netcdf.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <limits>
#include <print>
#include <source_location>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <variant>
#include <vector>

#include "mov/core/time.hpp"
#include "mov/core/utf8.hpp"
#include "mov/io/error.hpp"
#include "mov/io/file_type.hpp"
#include "mov/io/legacy_path.hpp"
#include "mov/io/legacy_session.hpp"

#ifndef MOV_FUZZ_SCRATCH_DIR
#error "MOV_FUZZ_SCRATCH_DIR names the directory the fuzzer writes its files to"
#endif

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data,
                                      std::size_t size);

// ASan: an allocation above this aborts instead of returning null.
extern "C" const char*
__asan_default_options();  // NOLINT(bugprone-reserved-identifier)
extern "C" const char*
__asan_default_options() {  // NOLINT(bugprone-reserved-identifier)
  return "max_allocation_size_mb=256:allocator_may_return_null=0";
}

namespace {

namespace io = mov::io;

void expect(bool ok,
            std::source_location where = std::source_location::current()) {
  if (not ok) {
    std::println(stderr, "oracle failed at line {}", where.line());
    std::abort();
  }
}

class Choices {
 public:
  Choices(const std::uint8_t* data, std::size_t size) : bytes_{data, size} {}
  /// The next byte; 1, which spoils nothing, when the input is used up.
  unsigned u8() { return next_ < bytes_.size() ? bytes_[next_++] : 1U; }
  /// True once in `n` times, never for a byte of 1.
  bool one_in(unsigned n) { return u8() % n == 0; }
  template <class T, std::size_t N>
  const T& pick(const std::array<T, N>& options) {
    return options[u8() % N];
  }

 private:
  std::span<const std::uint8_t> bytes_;
  std::size_t next_{0};
};

struct Variable {
  const char* name;
  nc_type type;
  bool of_rows;
};
constexpr auto variables = std::to_array<Variable>({
    {.name = "timeseries_filename", .type = NC_STRING, .of_rows = true},
    {.name = "timeseries_names", .type = NC_STRING, .of_rows = true},
    {.name = "timeseries_colors", .type = NC_STRING, .of_rows = true},
    {.name = "timeseries_filetype", .type = NC_INT, .of_rows = true},
    {.name = "timeseries_coldstartdate", .type = NC_STRING, .of_rows = true},
    {.name = "timeseries_stationfile", .type = NC_STRING, .of_rows = true},
    {.name = "timeseries_xshift", .type = NC_DOUBLE, .of_rows = true},
    {.name = "timeseries_yshift", .type = NC_DOUBLE, .of_rows = true},
    {.name = "timeseries_units", .type = NC_DOUBLE, .of_rows = true},
    {.name = "timeseries_checkState", .type = NC_INT, .of_rows = true},
    {.name = "timeseries_epsg", .type = NC_INT, .of_rows = true},
    {.name = "timeseries_dflowvar", .type = NC_STRING, .of_rows = true},
    {.name = "timeseries_layer", .type = NC_INT, .of_rows = true},
    {.name = "timeseries_linestyle", .type = NC_INT, .of_rows = true},
    {.name = "timeseries_plottitle", .type = NC_STRING, .of_rows = false},
    {.name = "timeseries_xlabel", .type = NC_STRING, .of_rows = false},
    {.name = "timeseries_ylabel", .type = NC_STRING, .of_rows = false},
    {.name = "timeseries_startdate", .type = NC_STRING, .of_rows = false},
    {.name = "timeseries_enddate", .type = NC_STRING, .of_rows = false},
    {.name = "timeseries_ymin", .type = NC_DOUBLE, .of_rows = false},
    {.name = "timeseries_ymax", .type = NC_DOUBLE, .of_rows = false},
    {.name = "timeseries_autodate", .type = NC_INT, .of_rows = false},
    {.name = "timeseries_autoy", .type = NC_INT, .of_rows = false},
});
constexpr auto types = std::to_array<nc_type>(
    {NC_BYTE, NC_CHAR, NC_SHORT, NC_INT, NC_FLOAT, NC_DOUBLE, NC_UBYTE,
     NC_USHORT, NC_UINT, NC_INT64, NC_UINT64, NC_STRING});
constexpr auto numbers =
    std::to_array<double>({0,
                           1,
                           2,
                           3,
                           4,
                           5,
                           -1,
                           -5.5,
                           4326,
                           26915,
                           3.28084,
                           -99990,
                           -99993,
                           1e300,
                           -1e300,
                           4326.5,
                           NC_FILL_DOUBLE,
                           NC_FILL_INT,
                           2147483648.0,
                           std::numeric_limits<double>::infinity(),
                           std::numeric_limits<double>::quiet_NaN()});
constexpr auto texts = std::to_array<const char*>({"",
                                                   "../data/run.61.nc",
                                                   "a.imeds",
                                                   "/data/a.imeds",
                                                   "..",
                                                   ".",
                                                   R"(\\host\share\a.nc)",
                                                   "//host/share/a.nc",
                                                   R"(C:\data\a.nc)",
                                                   R"(\\?\C:\a.nc)",
                                                   R"(a\..\..\b)",
                                                   "IMEDS",
                                                   "NETCDF",
                                                   "-99991",
                                                   "#00ff00",
                                                   "#00ff0g",
                                                   "2012-08-20 00:00:00",
                                                   "2012-08-31 23:59:59",
                                                   "2012-02-30 00:00:00",
                                                   "waterlevel",
                                                   "K\xc3\xbcste",
                                                   "\xff\xfe"});

std::string text(Choices& in) {
  if (in.one_in(32)) {
    // At and over the longest text a session may hold.
    std::string longest(io::max_legacy_text_bytes - 1 + (in.u8() % 3), 'x');
    return longest;
  }
  if (in.one_in(4)) {
    std::string bytes(in.u8() % 16, '\0');
    std::ranges::generate(bytes, [&in] { return static_cast<char>(in.u8()); });
    return bytes;
  }
  return in.pick(texts);
}

double number(Choices& in) { return in.pick(numbers); }

// What the file was made to be.
struct Plan {
  std::size_t rows;
  bool as_v4;  // every variable of v4's type and shape
};

// netCDF-C may refuse a choice (a value its type cannot hold); the file then
// lacks it, which is one more file to read.
Plan write(const std::filesystem::path& path, Choices& in) {
  Plan plan{.rows = in.u8() % 5U, .as_v4 = true};
  int nc = 0;
  expect(nc_create(path.c_str(), NC_NETCDF4 | NC_CLOBBER, &nc) == NC_NOERR);
  // v4's dimension of no rows is an unlimited one. A huge one has no data.
  const bool huge = in.one_in(32);
  if (huge) {
    plan = {.rows = std::size_t{1} << 40U, .as_v4 = false};
  }
  int rows = 0;
  int one = 0;
  int other = 0;
  expect(nc_def_dim(nc, "ntimeseries", plan.rows, &rows) == NC_NOERR);
  expect(nc_def_dim(nc, "one", 1, &one) == NC_NOERR);
  expect(nc_def_dim(nc, "other", 3, &other) == NC_NOERR);
  for (const Variable& v : variables) {
    if (in.one_in(16)) {
      // v4's files lack any but the first, by their age.
      plan.as_v4 = plan.as_v4 and &v != variables.data();
      continue;
    }
    const bool other_type = in.one_in(16);
    const bool other_shape = in.one_in(16);
    plan.as_v4 = plan.as_v4 and not other_type and not other_shape;
    const nc_type type = other_type ? in.pick(types) : v.type;
    const std::array dims{other_shape ? other : (v.of_rows ? rows : one),
                          other};
    const int rank = other_shape ? static_cast<int>(in.u8() % 3) : 1;
    int id = 0;
    if (nc_def_var(nc, v.name, type, rank, dims.data(), &id) != NC_NOERR) {
      plan.as_v4 = false;
      continue;
    }
    const bool over_rows = v.of_rows and not other_shape;
    if (over_rows and huge) {
      const std::size_t chunk = 1;
      nc_def_var_chunking(nc, id, NC_CHUNKED, &chunk);
      continue;
    }
    const std::size_t count =
        rank == 0 ? 1U : (other_shape ? 3U : (over_rows ? plan.rows : 1U));
    // A save that failed: the last elements are not written.
    const std::size_t written = in.one_in(8) ? in.u8() % (count + 1) : count;
    for (std::size_t i = 0; i < written; ++i) {
      const std::array<std::size_t, 2> at{i, 0};
      if (type == NC_STRING) {
        const std::string value = text(in);
        const char* c_string = in.one_in(16) ? nullptr : value.c_str();
        nc_put_var1_string(nc, id, at.data(), &c_string);
      } else {
        const double value = number(in);
        nc_put_var1_double(nc, id, at.data(), &value);
      }
    }
  }
  expect(nc_close(nc) == NC_NOERR);
  return plan;
}

void check_text(const std::string& value) {
  expect(mov::core::is_valid_utf8(value));
}

void check_path(const io::LegacyPath& path) {
  check_text(path.stored);
  expect(path.stored.size() <= io::max_legacy_text_bytes);
  const std::string name = path.file_name.string();
  expect(not name.empty() and not name.contains('/'));
  // The session is on no server: none is opened unasked.
  if (const auto* open = std::get_if<io::OpenableFile>(&path.location)) {
    expect(not open->path.string().starts_with("//"));
  }
}

void check_unusable(const std::vector<io::UnusableSetting>& unusable) {
  std::ranges::for_each(unusable, [](const io::UnusableSetting& u) {
    check_text(u.found);
    expect(u.found.size() <= io::ParseError::max_context_bytes);
  });
}

void check_row(const io::LegacyRow& row) {
  check_path(row.file);
  check_text(row.name);
  if (row.station_file) {
    check_path(*row.station_file);
  }
  expect(not row.crs or row.crs->code() > 0);
  expect(std::chrono::abs(row.time_shift.value_or(std::chrono::milliseconds{
             0})) <= std::chrono::milliseconds{mov::core::max_abs_time_ms});
  expect(not row.kind or not row.kind->candidates().empty());
  if (row.dflow) {
    check_text(row.dflow->variable);
    expect(not row.dflow->variable.empty() and row.dflow->layer >= 1);
  }
  check_unusable(row.unusable);
}

void check_session(const io::LegacySession& session, std::size_t rows) {
  expect(session.rows.size() == rows);
  for (const auto& row : session.rows) {
    if (row) {
      check_row(*row);
    } else {
      check_text(row.error().name);
      check_text(row.error().found);
    }
  }
  if (not session.dates) {
    check_text(session.dates.error().found);
  } else if (*session.dates) {
    expect((*session.dates)->first <= (*session.dates)->last);
  }
}

std::filesystem::path scratch_file() {
  static const std::filesystem::path path = [] {
    // MOV_FUZZ_SCRATCH: a faster directory than the build tree's.
    const char* chosen = std::getenv("MOV_FUZZ_SCRATCH");
    const std::filesystem::path dir{chosen != nullptr ? chosen
                                                      : MOV_FUZZ_SCRATCH_DIR};
    std::error_code error;
    std::filesystem::create_directories(dir, error);
    expect(std::filesystem::is_directory(dir));
    return dir / ("session-" + std::to_string(::getpid()) + ".mvs");
  }();
  return path;
}

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data,
                                      std::size_t size) {
  Choices in{data, size};
  const std::filesystem::path path = scratch_file();
  const Plan plan = write(path, in);

  const auto got = io::read_legacy_session(path, {});
  expect(got.has_value() or not plan.as_v4);
  if (got) {
    check_session(got->value, plan.rows);
    // detect_file sends the reader every file it can read.
    const auto type = io::detect_file(path);
    expect(type.has_value() and
           io::file_type_of(*type) == io::FileType::legacy_session);
  }
  if (got and plan.as_v4) {
    expect(std::ranges::none_of(got->warnings, [](const io::Warning& w) {
      return w.code == io::WarningCode::skipped_variable;
    }));
  }
  std::error_code ignored;
  std::filesystem::remove(path, ignored);
  return 0;
}

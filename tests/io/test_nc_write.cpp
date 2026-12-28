// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// write_netcdf_atomic and NewFile, the write capability: the old file stays
// until the new one is complete, and text is written by its byte length.

#include <netcdf.h>

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <cerrno>
#include <concepts>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <fstream>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <variant>
#include <vector>

#if defined(__linux__)
#include <sys/resource.h>

#include <csignal>
#endif

#include "internal.hpp"
#include "mov/io/detail/atomic_file.hpp"
#include "mov/io/error.hpp"
#include "mov/io/netcdf/file.hpp"
#include "mov/test/scratch_dir.hpp"
#include "nc_counts.hpp"
#include "nc_test_helpers.hpp"

namespace {

using namespace std::literals;
using mov::io::Error;
using mov::io::FileError;
using mov::io::FileOp;
using mov::io::FormatErrc;
using mov::io::FormatError;
using mov::io::detail::AtomicStage;
using mov::io::detail::FaultInjector;
using mov::io::nc::DimInfo;
using mov::io::nc::File;
using mov::io::nc::global;
using mov::io::nc::NewFile;
using mov::io::nc::Slab;
using mov::io::nc::VarInfo;
using mov::io::nc::VarOptions;
using mov::io::nc::write_netcdf_atomic;
using mov::io::nc::detail::open_file_image;
using mov::io::nc::detail::write_netcdf_atomic_impl;
using mov::test::entry_names;
using mov::test::read_bytes;
using mov::test::ScratchDir;
using mov::test::write_bytes;
using mov::test::nc::error_of;
using mov::test::nc::LibraryStatus;
using mov::test::nc::NcError;
using mov::test::nc::NcOp;
using mov::test::nc::NcStatus;
using mov::test::nc::open;
using mov::test::nc::ReadLimits;
using mov::test::nc::status_of;
using mov::test::nc::WrapperFault;
namespace ncgen = mov::test::ncgen;
namespace counts = mov::test::nc_counts;

constexpr int nc_format_netcdf4 = 3;  // NC_FORMAT_NETCDF4
constexpr int nc_double = 6;          // NC_DOUBLE
constexpr int nc_char = 2;            // NC_CHAR
constexpr int nc_ehdferr = -101;      // NC_EHDFERR

// A small station file: dims station = 2, name_len = 12, time = 3.
std::expected<void, Error> station_file(NewFile& f) {
  const auto station = f.define_dim("station", 2);
  const auto name_len = f.define_dim("name_len", 12);
  const auto time = f.define_dim("time", 3);
  if (not station or not name_len or not time) {
    return std::unexpected{Error{station.error()}};
  }
  const std::array<DimInfo, 2> names{*station, *name_len};
  const std::array<DimInfo, 2> data{*station, *time};
  return f.define_char_var("station_name", names)
      .and_then([&](const VarInfo&) {
        return f.define_var<double>(
            "zeta", data,
            VarOptions<double>{.fill = -99999.0,
                               .deflate_level = 2,
                               .chunks = std::vector<std::size_t>{1, 3}});
      })
      .and_then(
          [&](const VarInfo&) { return f.put_att("zeta", "units", "m"sv); })
      .and_then([&] {
        return f.put_att(global, "title", "Gen\xc3\xa8ve \xe2\x9c\x93"sv);
      })
      .and_then([&] {
        const std::array<std::int32_t, 1> epsg{4326};
        return f.put_att(global, "epsg", epsg);  // T deduced
      })
      .and_then([&] { return f.end_define(); })
      .and_then([&] {
        const std::vector<std::string_view> rows{"Grand Isle"sv, "\xc3\xa9"sv};
        return f.put_char_rows("station_name", rows);
      })
      .and_then([&] {
        const std::vector<double> values{1, 2, 3, 4, 5, 6};
        return f.put("zeta", values,
                     {{.start = 0, .count = 2}, {.start = 0, .count = 3}});
      })
      .transform_error(mov::io::lift<Error>);
}

// Whether a file can be created in `dir` (false unless running as root when
// the directory is read-only).
bool can_create_in(const std::filesystem::path& dir) {
  const auto probe = dir / "probe";
  std::ofstream out{probe};
  const bool created = out.is_open();
  out.close();
  std::error_code ignored;
  std::filesystem::remove(probe, ignored);
  return created;
}

template <class F>
concept CanDefine = requires(F& f) { f.define_dim("n", 1); };

Error out_of_memory(const std::filesystem::path& target) {
  return Error{
      FileError{.op = FileOp::write,
                .path = target,
                .ec = std::make_error_code(std::errc::not_enough_memory)}};
}

// Closes the file the last write gave up. The shims' failure was no real one,
// so it is whole; left open, a debug HDF5 may abort when the process exits.
void close_given_up_file() {
  REQUIRE(nc_close(counts::counts().last_created) == NC_NOERR);
}

// The process's working directory while it lives.
class WorkingDirectory {
 public:
  explicit WorkingDirectory(const std::filesystem::path& dir) {
    std::filesystem::current_path(dir);
  }
  WorkingDirectory(const WorkingDirectory&) = delete;
  WorkingDirectory& operator=(const WorkingDirectory&) = delete;
  WorkingDirectory(WorkingDirectory&&) = delete;
  WorkingDirectory& operator=(WorkingDirectory&&) = delete;
  ~WorkingDirectory() {
    std::error_code ignored;
    std::filesystem::current_path(before_, ignored);
  }

 private:
  std::filesystem::path before_ = std::filesystem::current_path();
};

// Must not be called.
std::expected<void, Error> fail_test(NewFile&) {
  throw std::logic_error{"the body must not run"};
}

}  // namespace

TEST_CASE("write_netcdf_atomic writes a netCDF-4 file", "[io][netcdf]") {
  const ScratchDir dir;
  const auto target = dir / "out.nc";
  REQUIRE(write_netcdf_atomic(target, ReadLimits{}, station_file).has_value());
  CHECK(entry_names(dir.path()) == std::vector<std::string>{"out.nc"});
  CHECK(ncgen::raw_format(target) == nc_format_netcdf4);
  CHECK(ncgen::raw_var_type(target, "zeta") == nc_double);
  CHECK(ncgen::raw_double_fill(target, "zeta") == -99999.0);
  const auto storage = ncgen::raw_storage(target, "zeta");
  CHECK(storage.shuffle == 1);
  CHECK(storage.deflate == 1);
  CHECK(storage.level == 2);
  CHECK(storage.chunks == std::vector<std::size_t>{1, 3});
  CHECK(ncgen::raw_doubles(target, "zeta") ==
        std::vector<double>{1, 2, 3, 4, 5, 6});
  // NUL-padded rows of the byte length.
  CHECK(ncgen::raw_chars(target, "station_name") ==
        "Grand Isle\0\0"s + "\xc3\xa9\0\0\0\0\0\0\0\0\0\0"s);
  // Read back through the wrapper.
  const File file = open(target);
  CHECK(file.text_att(global, "title").value() == "Gen\xc3\xa8ve \xe2\x9c\x93");
  CHECK(file.numeric_att<std::int32_t>(global, "epsg").value() ==
        std::vector<std::int32_t>{4326});
}

TEST_CASE("put_att and put_char_rows write byte lengths (B15)",
          "[io][netcdf][regression][B15]") {
  const ScratchDir dir;
  const auto target = dir / "b15.nc";
  // "Gen\u00e8ve \u2713" is 8 characters and 11 bytes; v4 wrote
  // QString::length().
  REQUIRE(write_netcdf_atomic(target, ReadLimits{}, station_file).has_value());
  const auto title = ncgen::raw_att(target, "", "title");
  CHECK(title.xtype == nc_char);
  CHECK(title.length == 11);
  CHECK(title.bytes == "Gen\xc3\xa8ve \xe2\x9c\x93");
  CHECK(ncgen::raw_att(target, "zeta", "units").length == 1);
  // A row longer than the dimension is refused, not cut or over-read.
  const auto too_long =
      write_netcdf_atomic(dir / "long.nc", ReadLimits{}, [](NewFile& f) {
        const auto station = f.define_dim("station", 1).value();
        const auto len = f.define_dim("name_len", 4).value();
        const std::array<DimInfo, 2> dims{station, len};
        const std::array<std::string, 1> rows{"Grand"s};
        return f.define_char_var("name", dims).and_then([&](const VarInfo&) {
          return f.put_char_rows("name", rows);
        });
      });
  CHECK(status_of(error_of(too_long)) == NcStatus{WrapperFault::name_too_long});
  CHECK(entry_names(dir.path()) == std::vector<std::string>{"b15.nc"});
}

TEST_CASE("the define and put checks", "[io][netcdf][regression][B4]") {
  const ScratchDir dir;
  const auto result =
      write_netcdf_atomic(dir / "x.nc", ReadLimits{}, [](NewFile& f) {
        CHECK(error_of(f.define_dim("t", 0)) ==
              NcError{.status = WrapperFault::zero_length_dim,
                      .op = NcOp::def_dim,
                      .object = "t",
                      .file = f.path()});
        const DimInfo n = f.define_dim("n", 3).value();
        const std::array<DimInfo, 1> dims{n};
        REQUIRE(f.define_var<double>("d", dims, {}).has_value());
        REQUIRE(f.define_var<float>("f", dims, {}).has_value());
        REQUIRE(f.define_char_var("c", dims).has_value());
        CHECK(error_of(f.define_var<double>(
                           "chunked", dims,
                           {.chunks = std::vector<std::size_t>{1, 1}}))
                  .status == NcStatus{WrapperFault::rank_mismatch});
        const Slab all{{.start = 0, .count = 3}};
        const std::array<float, 3> floats{1, 2, 3};
        const std::array<double, 3> doubles{1, 2, 3};
        const std::array<double, 2> two{1, 2};
        // B4: a float buffer is never written into a double variable.
        CHECK(error_of(f.put<float>("d", floats, all)).status ==
              NcStatus{WrapperFault::type_mismatch});
        CHECK(error_of(f.put<double>("d", two, all)).status ==
              NcStatus{WrapperFault::count_mismatch});
        CHECK(error_of(f.put<double>("d", doubles, {})).status ==
              NcStatus{WrapperFault::rank_mismatch});
        CHECK(error_of(f.put_char_rows("d", std::vector<std::string_view>{}))
                  .status == NcStatus{WrapperFault::type_mismatch});
        CHECK(error_of(f.put_char_rows("c", std::vector<std::string_view>{}))
                  .status == NcStatus{WrapperFault::rank_mismatch});
        CHECK(error_of(
                  f.put_att(global, "big",
                            std::string(mov::io::ReadLimits{}.max_att_bytes + 1,
                                        'x')))
                  .status == NcStatus{WrapperFault::too_large});
        CHECK(error_of(f.put_att("nope", "units", "m"sv)).status ==
              NcStatus{LibraryStatus{-49}});  // NC_ENOTVAR
        CHECK(f.put<float>("f", floats, all).has_value());
        CHECK(f.put<double>("d", doubles, all).has_value());
        return std::expected<void, Error>{};
      });
  CHECK(result.has_value());
}

TEST_CASE("a failed body leaves the target and no temporary file",
          "[io][netcdf]") {
  const ScratchDir dir;
  const auto target = dir / "out.nc";
  write_bytes(target, "old content");
  const FormatError refusal{.code = FormatErrc::empty_collection,
                            .subject = "stations"};
  const auto result =
      write_netcdf_atomic(target, ReadLimits{},
                          [&](NewFile& f) -> std::expected<void, FormatError> {
                            REQUIRE(f.define_dim("n", 3).has_value());
                            return std::unexpected{refusal};
                          });
  CHECK(error_of(result) == Error{refusal});
  CHECK(read_bytes(target) == "old content");
  CHECK(entry_names(dir.path()) == std::vector<std::string>{"out.nc"});
  // A body that throws.
  CHECK_THROWS_AS(static_cast<void>(write_netcdf_atomic(
                      target, ReadLimits{},
                      [](NewFile& f) -> std::expected<void, Error> {
                        REQUIRE(f.define_dim("n", 3).has_value());
                        throw std::runtime_error{"body"};
                      })),
                  std::runtime_error);
  CHECK(read_bytes(target) == "old content");
  CHECK(entry_names(dir.path()) == std::vector<std::string>{"out.nc"});
}

TEST_CASE("a fault at every stage leaves the target as it was",
          "[io][netcdf][regression][B19]") {
  const ScratchDir dir;
  const auto target = dir / "out.nc";
  write_bytes(target, "old content");
  const std::error_code io_error = std::make_error_code(std::errc::io_error);
  const std::array<std::pair<AtomicStage, FileOp>, 5> stages{{
      {AtomicStage::create, FileOp::create},
      {AtomicStage::body, FileOp::write},
      {AtomicStage::close, FileOp::close},
      {AtomicStage::fsync_file, FileOp::fsync},
      {AtomicStage::rename, FileOp::rename},
  }};
  for (const auto& [stage, op] : stages) {
    CAPTURE(static_cast<int>(stage));
    const auto result = write_netcdf_atomic_impl(
        target, ReadLimits{}, station_file, FaultInjector{.fail_at = stage});
    CHECK(error_of(result) ==
          Error{FileError{.op = op, .path = target, .ec = io_error}});
    CHECK(read_bytes(target) == "old content");
    CHECK(entry_names(dir.path()) == std::vector<std::string>{"out.nc"});
  }
  // The directory fsync fails after the rename: the target is new.
  const auto late = write_netcdf_atomic_impl(
      target, ReadLimits{}, station_file,
      FaultInjector{.fail_at = AtomicStage::fsync_dir});
  CHECK(error_of(late) ==
        Error{FileError{
            .op = FileOp::fsync_dir, .path = target, .ec = io_error}});
  CHECK(ncgen::raw_format(target) == nc_format_netcdf4);
  CHECK(entry_names(dir.path()) == std::vector<std::string>{"out.nc"});
}

TEST_CASE("the temporary file is created exclusively", "[io][netcdf]") {
  const ScratchDir dir;
  const auto target = dir / "out.nc";
  const FaultInjector fixed{.temp_suffix = 0xABCDEF};
  const auto temp = mov::io::detail::temp_path_for(target, fixed.temp_suffix);
  write_bytes(temp, "someone else's");
  const auto result =
      write_netcdf_atomic_impl(target, ReadLimits{}, fail_test, fixed);
  CHECK(error_of(result) ==
        Error{FileError{.op = FileOp::create,
                        .path = target,
                        .ec = std::make_error_code(std::errc::file_exists)}});
  CHECK(read_bytes(temp) == "someone else's");
  CHECK(not std::filesystem::exists(target));
}

TEST_CASE("a missing directory and a full disk are the system's errors",
          "[io][netcdf]") {
  const ScratchDir dir;
  const auto lost = dir / "gone" / "out.nc";
  CHECK(error_of(write_netcdf_atomic(lost, ReadLimits{}, fail_test)) ==
        Error{FileError{
            .op = FileOp::create,
            .path = lost,
            .ec = std::make_error_code(std::errc::no_such_file_or_directory)}});
  const auto no_space = std::make_error_code(std::errc::no_space_on_device);
  const auto target = dir / "out.nc";
  for (const auto& [stage, op] :
       {std::pair{AtomicStage::body, FileOp::write},
        std::pair{AtomicStage::close, FileOp::close},
        std::pair{AtomicStage::fsync_file, FileOp::fsync}}) {
    CAPTURE(static_cast<int>(stage));
    CHECK(error_of(write_netcdf_atomic_impl(
              target, ReadLimits{}, station_file,
              FaultInjector{.fail_at = stage, .code = no_space})) ==
          Error{FileError{.op = op, .path = target, .ec = no_space}});
    CHECK(entry_names(dir.path()).empty());
  }
}

#if defined(__linux__)

namespace {

/// No file of the process may grow past `bytes` while it lives: write(2) then
/// fails with EFBIG, as it does with ENOSPC on a full disk.
class FileSizeLimit {
 public:
  explicit FileSizeLimit(rlim_t bytes) {
    REQUIRE(::getrlimit(RLIMIT_FSIZE, &before_) == 0);
    // The signal that comes with it would end the process.
    handler_ = std::signal(SIGXFSZ, SIG_IGN);
    const rlimit limited{.rlim_cur = bytes, .rlim_max = before_.rlim_max};
    REQUIRE(::setrlimit(RLIMIT_FSIZE, &limited) == 0);
  }
  FileSizeLimit(const FileSizeLimit&) = delete;
  FileSizeLimit& operator=(const FileSizeLimit&) = delete;
  FileSizeLimit(FileSizeLimit&&) = delete;
  FileSizeLimit& operator=(FileSizeLimit&&) = delete;
  ~FileSizeLimit() {
    ::setrlimit(RLIMIT_FSIZE, &before_);
    static_cast<void>(std::signal(SIGXFSZ, handler_));
  }

 private:
  rlimit before_{};
  void (*handler_)(int) = SIG_DFL;
};

}  // namespace

// HDF5 on the disk could not let go of a file it had failed to write: the abort
// ended the process.
TEST_CASE("a disk that takes no more fails the write, not the process",
          "[io][netcdf][regression][linux]") {
  const ScratchDir dir;
  const auto target = dir / "out.nc";
  write_bytes(target, "old content");
  for (const rlim_t room : {rlim_t{0}, rlim_t{1000}, rlim_t{5000}}) {
    CAPTURE(room);
    const auto result = [&] {
      const FileSizeLimit limit{room};
      return write_netcdf_atomic(target, ReadLimits{}, station_file);
    }();
    const Error error = error_of(result);
    const auto* const file = std::get_if<FileError>(&error);
    REQUIRE(file != nullptr);
    CHECK(file->ec == std::errc::file_too_large);
    CHECK(read_bytes(target) == "old content");
    CHECK(entry_names(dir.path()) == std::vector<std::string>{"out.nc"});
  }
  // And the next one is written.
  CHECK(write_netcdf_atomic(target, ReadLimits{}, station_file).has_value());
}

#endif

TEST_CASE("a file built in memory is the one nc_create writes",
          "[io][netcdf]") {
  const ScratchDir dir;
  const auto target = dir / "out.nc";
  REQUIRE(write_netcdf_atomic(target, ReadLimits{}, [](NewFile& f) {
            const DimInfo n = f.define_dim("n", 3).value();
            const std::array<DimInfo, 1> dims{n};
            REQUIRE(f.define_var<double>("zeta", dims, {}).has_value());
            REQUIRE(f.define_var<double>("alpha", dims, {}).has_value());
            return std::expected<void, Error>{};
          }).has_value());
  const auto on_disk = dir / "disk.nc";
  int ncid = 0;
  int dim = 0;
  int var = 0;
  REQUIRE(nc_create(on_disk.string().c_str(), NC_NETCDF4, &ncid) == NC_NOERR);
  REQUIRE(nc_def_dim(ncid, "n", 3, &dim) == NC_NOERR);
  REQUIRE(nc_def_var(ncid, "zeta", NC_DOUBLE, 1, &dim, &var) == NC_NOERR);
  REQUIRE(nc_def_var(ncid, "alpha", NC_DOUBLE, 1, &dim, &var) == NC_NOERR);
  REQUIRE(nc_close(ncid) == NC_NOERR);
  CHECK(read_bytes(target) == read_bytes(on_disk));
  // In the order defined, not by name, and open to other programs' edits: a
  // file of nc_create_mem is neither.
  REQUIRE(nc_open(target.string().c_str(), NC_WRITE, &ncid) == NC_NOERR);
  int zeta = -1;
  CHECK(nc_inq_varid(ncid, "zeta", &zeta) == NC_NOERR);
  CHECK(zeta == 0);
  CHECK(nc_close(ncid) == NC_NOERR);
}

TEST_CASE("a read-only target is not replaced", "[io][netcdf][posix]") {
  const ScratchDir dir;
  const auto target = dir / "out.nc";
  write_bytes(target, "old content");
  std::filesystem::permissions(target, std::filesystem::perms::owner_read,
                               std::filesystem::perm_options::replace);
  const auto result =
      write_netcdf_atomic_impl(target, ReadLimits{}, fail_test, {});
  CHECK(error_of(result) ==
        Error{FileError{
            .op = FileOp::open,
            .path = target,
            .ec = std::make_error_code(std::errc::permission_denied)}});
  CHECK(entry_names(dir.path()) == std::vector<std::string>{"out.nc"});
}

TEST_CASE("an unwritable directory is an error, not a partial file (B6)",
          "[io][netcdf][regression][B6][posix]") {
  const ScratchDir dir;
  const auto locked = dir / "locked";
  std::filesystem::create_directory(locked);
  write_bytes(locked / "out.nc", "old content");
  std::filesystem::permissions(
      locked,
      std::filesystem::perms::owner_read | std::filesystem::perms::owner_exec,
      std::filesystem::perm_options::replace);
  if (can_create_in(locked)) {
    SKIP("running as root: permissions are not enforced");
  }
  const auto result =
      write_netcdf_atomic(locked / "out.nc", ReadLimits{}, station_file);
  CHECK(error_of(result) ==
        Error{FileError{
            .op = FileOp::create,
            .path = locked / "out.nc",
            .ec = std::make_error_code(std::errc::permission_denied)}});
  CHECK(read_bytes(locked / "out.nc") == "old content");
  CHECK(entry_names(locked) == std::vector<std::string>{"out.nc"});
}

TEST_CASE("a close that fails is reported and never followed by an abort",
          "[io][netcdf][linux]") {
  if constexpr (not counts::available) {
    SKIP("needs the --wrap shims (Linux)");
  }
  const ScratchDir dir;
  const auto target = dir / "out.nc";
  write_bytes(target, "old content");
  const auto before = counts::counts();
  counts::counts().fail_next_closes = 1;
  const auto result = write_netcdf_atomic(target, ReadLimits{}, station_file);
  CHECK(error_of(result) == out_of_memory(target));
  CHECK(read_bytes(target) == "old content");
  CHECK(entry_names(dir.path()) == std::vector<std::string>{"out.nc"});
  CHECK(counts::counts().abort_calls == before.abort_calls);
}

TEST_CASE("a sync that fails is reported and the file given up",
          "[io][netcdf][linux]") {
  if constexpr (not counts::available) {
    SKIP("needs the --wrap shims (Linux)");
  }
  const ScratchDir dir;
  const auto target = dir / "out.nc";
  write_bytes(target, "old content");
  const auto before = counts::counts();
  counts::counts().fail_next_syncs = 1;
  const auto result = write_netcdf_atomic(target, ReadLimits{}, station_file);
  CHECK(error_of(result) == out_of_memory(target));
  CHECK(read_bytes(target) == "old content");
  CHECK(entry_names(dir.path()) == std::vector<std::string>{"out.nc"});
  CHECK(counts::counts().abort_calls == before.abort_calls);
  CHECK(counts::counts().close_calls == before.close_calls);
  close_given_up_file();
}

TEST_CASE("a file the library fails to make is out of memory",
          "[io][netcdf][linux]") {
  if constexpr (not counts::available) {
    SKIP("needs the --wrap shims (Linux)");
  }
  const ScratchDir dir;
  const auto target = dir / "out.nc";
  counts::counts().fail_next_creates = 1;
  CHECK(error_of(write_netcdf_atomic(target, ReadLimits{}, fail_test)) ==
        out_of_memory(target));
  CHECK(entry_names(dir.path()).empty());
}

// After a failed allocation inside HDF5 the file cannot be let go of: nc_abort
// follows a null pointer. After any other failure the file is whole, and
// aborting it frees its memory.
TEST_CASE("a write that ran out of memory is not aborted, any other is",
          "[io][netcdf][linux]") {
  if constexpr (not counts::available) {
    SKIP("needs the --wrap shims (Linux)");
  }
  const ScratchDir dir;
  const auto target = dir / "out.nc";
  const auto fail_with = [&](int status) {
    return error_of(write_netcdf_atomic(
        target, ReadLimits{},
        [status](NewFile& f) -> std::expected<void, NcError> {
          REQUIRE(f.define_dim("n", 3).has_value());
          return std::unexpected{NcError{.status = LibraryStatus{status},
                                         .op = NcOp::put_var,
                                         .object = "zeta",
                                         .file = f.path()}};
        }));
  };
  const auto before = counts::counts();
  for (const int status : {EACCES, NC_ENOMEM, nc_ehdferr}) {
    CAPTURE(status);
    CHECK(fail_with(status) == out_of_memory(target));
    CHECK(counts::counts().abort_calls == before.abort_calls);
    close_given_up_file();
  }
  CHECK(fail_with(NC_ENAMEINUSE) ==
        Error{NcError{.status = LibraryStatus{NC_ENAMEINUSE},
                      .op = NcOp::put_var,
                      .object = "zeta",
                      .file = target}});
  CHECK(counts::counts().abort_calls == before.abort_calls + 1);
  CHECK(entry_names(dir.path()).empty());
}

// HDF5 tells its open files apart by name only here, and netCDF-C opens a
// relative name as it is given.
TEST_CASE("the bytes of a file are taken only when one open file has its name",
          "[io][netcdf]") {
  const ScratchDir dir;
  const WorkingDirectory here{dir.path()};
  const std::string name = "mov-new-file-of-the-test";
  const auto make = [&name](int mode) {
    int ncid = 0;
    REQUIRE(nc_create(name.c_str(), NC_NETCDF4 | mode, &ncid) == NC_NOERR);
    REQUIRE(nc_enddef(ncid) == NC_NOERR);
    REQUIRE(nc_sync(ncid) == NC_NOERR);
    return ncid;
  };
  REQUIRE(nc_close(make(NC_CLOBBER)) == NC_NOERR);
  std::string image;
  CHECK(open_file_image(name, image) == NC_EDISKLESS);  // none

  const int built = make(NC_DISKLESS);
  CHECK(open_file_image(name, image) == NC_NOERR);
  CHECK_FALSE(image.empty());

  int other = 0;
  REQUIRE(nc_open(name.c_str(), NC_NOWRITE, &other) == NC_NOERR);
  image.clear();
  CHECK(open_file_image(name, image) == NC_EDISKLESS);  // two
  CHECK(image.empty());
  CHECK(nc_close(other) == NC_NOERR);
  CHECK(nc_close(built) == NC_NOERR);
}

TEST_CASE("an abandoned write in define mode makes netCDF-C delete nothing",
          "[io][netcdf][linux]") {
  if constexpr (not counts::available) {
    SKIP("needs the --wrap shims (Linux)");
  }
  // In define mode NC4_abort remove()s the file of its name, which for a file
  // in memory is another's, in the working directory. The wrapper ends define
  // mode before aborting.
  const ScratchDir dir;
  const auto before = counts::counts();
  const auto result =
      write_netcdf_atomic(dir / "out.nc", ReadLimits{},
                          [](NewFile& f) -> std::expected<void, Error> {
                            REQUIRE(f.define_dim("n", 3).has_value());
                            return std::unexpected{Error{mov::io::Cancelled{}}};
                          });
  CHECK(std::holds_alternative<mov::io::Cancelled>(error_of(result)));
  CHECK(counts::counts().remove_calls == before.remove_calls);
  CHECK(counts::counts().abort_calls == before.abort_calls + 1);
  CHECK(entry_names(dir.path()).empty());
}

TEST_CASE("NewFile is the only way to write", "[io][netcdf]") {
  STATIC_REQUIRE(not std::copyable<NewFile>);
  STATIC_REQUIRE(not std::movable<NewFile>);
  STATIC_REQUIRE(not CanDefine<File>);
  STATIC_REQUIRE(CanDefine<NewFile>);
}

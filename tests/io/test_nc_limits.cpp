// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Files whose names and counts are over netCDF's limits (NC_MAX_NAME,
// NC_MAX_VAR_DIMS, NC_MAX_DIMS) or over the size of the file. netCDF-C fixed
// its part after 4.9.3; the overlay port cmake/vcpkg-ports/netcdf-c has the
// fixes (tools/dev/README.md, "netCDF-C").

#include <netcdf.h>

#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <ios>
#include <string>
#include <string_view>
#include <vector>

#include "mov/io/netcdf/file.hpp"
#include "nc_raw.hpp"
#include "nc_test_helpers.hpp"

namespace {

using mov::io::nc::File;
using mov::io::nc::VarInfo;
using mov::test::nc::error_of;
using mov::test::nc::Fixtures;
using mov::test::nc::LibraryStatus;
using mov::test::nc::must;
using mov::test::nc::NcStatus;
using mov::test::nc::open;
using mov::test::nc::status_of;
using mov::test::nc::value_of;
using mov::test::ncgen::Raw;

// The header of a classic file, written field by field: netCDF-C writes none
// that is over its limits. The version is 1, or 5 (64-bit counts).
class Header {
 public:
  explicit Header(int version) : version_{version} {
    bytes_ = {'C', 'D', 'F', static_cast<char>(version)};
    count(0);  // records
  }
  Header& number(std::uint32_t value) { return big_endian(value, 4); }
  Header& count(std::uint64_t value) {
    return big_endian(value, version_ == 5 ? 8 : 4);
  }
  // Padded to four bytes, as every name of a header.
  Header& name(std::string_view text) {
    count(text.size());
    bytes_ += text;
    bytes_.append((4 - text.size() % 4) % 4, '\0');
    return *this;
  }
  Header& dimensions(std::uint64_t n) { return number(0x0A).count(n); }
  Header& variables(std::uint64_t n) { return number(0x0B).count(n); }
  Header& attributes(std::uint64_t n) { return number(0x0C).count(n); }
  Header& none() { return number(0).count(0); }
  // The end of a variable without attributes: NC_INT, its size and offset.
  Header& int_data() {
    none().number(NC_INT).count(4);
    return big_endian(1024, version_ == 1 ? 4 : 8);
  }

  // The file: the header, then zeros, enough for any small header and data.
  [[nodiscard]] std::filesystem::path write(const Fixtures& fx) const {
    return write(fx, bytes_ + std::string(8192, '\0'));
  }
  // The file ends with the header.
  [[nodiscard]] std::filesystem::path write_only(const Fixtures& fx) const {
    return write(fx, bytes_);
  }

 private:
  [[nodiscard]] static std::filesystem::path write(const Fixtures& fx,
                                                   const std::string& bytes) {
    const auto path = fx.path("header.nc");
    std::ofstream{path, std::ios::binary | std::ios::trunc} << bytes;
    return path;
  }
  Header& big_endian(std::uint64_t value, int bytes) {
    for (int shift = 8 * (bytes - 1); shift >= 0; shift -= 8) {
      bytes_ +=
          static_cast<char>((value >> static_cast<unsigned>(shift)) & 0xFFU);
    }
    return *this;
  }

  int version_;
  std::string bytes_;
};

const std::string long_name(300, 'n');
const std::string cut_name(NC_MAX_NAME, 'n');

int inq_attname(const std::filesystem::path& path, std::string& name) {
  const Raw file{path, Raw::Open{}};
  std::array<char, NC_MAX_NAME + 1> buffer{};
  const int status = nc_inq_attname(file.id(), NC_GLOBAL, 0, buffer.data());
  name = buffer.data();
  return status;
}

NcStatus open_status(const std::filesystem::path& path) {
  return must(status_of(error_of(File::open(path, {}))));
}

}  // namespace

TEST_CASE("classic: a name longer than NC_MAX_NAME is cut", "[io][netcdf]") {
  const Fixtures fx;
  const int version = GENERATE(1, 5);
  CAPTURE(version);
  SECTION("of a dimension") {
    Header h{version};
    h.dimensions(1).name(long_name).count(3).none();
    h.variables(1).name("v").count(1).count(0).int_data();
    const VarInfo v = must(value_of(open(h.write(fx)).find_var("v")));
    REQUIRE(v.dims.size() == 1);
    CHECK(v.dims.front().name.view() == cut_name);
    CHECK(v.dims.front().length == 3);
  }
  SECTION("of a variable") {
    Header h{version};
    h.none().none().variables(1).name(long_name).count(0).int_data();
    const auto variables = value_of(open(h.write(fx)).variables());
    REQUIRE(variables.size() == 1);
    CHECK(variables.front().name.view() == cut_name);
  }
  SECTION("of an attribute") {
    Header h{version};
    h.none().attributes(1).name(long_name).number(NC_CHAR).name("abcd").none();
    std::string name;
    CHECK(inq_attname(h.write(fx), name) == NC_NOERR);
    CHECK(name == cut_name);
  }
}

TEST_CASE("classic: a variable of more than NC_MAX_VAR_DIMS dimensions",
          "[io][netcdf]") {
  const Fixtures fx;
  Header h{1};
  h.dimensions(1).name("d").count(1).none();
  h.variables(1).name("v").count(NC_MAX_VAR_DIMS + 1);
  for (int i = 0; i < NC_MAX_VAR_DIMS + 1; ++i) {
    h.count(0);
  }
  h.int_data();
  CHECK(open_status(h.write(fx)) == NcStatus{LibraryStatus{NC_EMAXDIMS}});
}

TEST_CASE("classic: a count whose size in bytes overflows is an error",
          "[io][netcdf]") {
  constexpr std::uint64_t two_to_61 = std::uint64_t{1} << 61U;
  const Fixtures fx;
  Header h{5};
  SECTION("of dimensions") {
    h.dimensions(two_to_61).name("d").count(1);
    CHECK(open_status(h.write(fx)) == NcStatus{LibraryStatus{NC_ERANGE}});
  }
  SECTION("of variables") {
    h.none().none().variables(two_to_61).name("v").count(0).int_data();
    CHECK(open_status(h.write(fx)) == NcStatus{LibraryStatus{NC_ERANGE}});
  }
  SECTION("of an attribute's values") {
    h.none().attributes(1).name("a").number(NC_DOUBLE).count(two_to_61);
    CHECK(open_status(h.write(fx)) == NcStatus{LibraryStatus{NC_ENOMEM}});
  }
}

TEST_CASE("classic: a name longer than the file is an error", "[io][netcdf]") {
  const Fixtures fx;
  Header h{5};
  h.dimensions(1).count(std::uint64_t{1} << 40U);
  CHECK(open_status(h.write(fx)) == NcStatus{LibraryStatus{NC_ETRUNC}});
}

TEST_CASE("classic: a file that ends with its record count is an error",
          "[io][netcdf]") {
  const Fixtures fx;
  CHECK(open_status(Header{5}.write_only(fx)) ==
        NcStatus{LibraryStatus{NC_ENOTNC}});
}

TEST_CASE("netCDF-4: a name longer than NC_MAX_NAME is an error",
          "[io][netcdf]") {
  const Fixtures fx;
  const auto path = fx.path("names.nc");
  {
    Raw f{path};
    f.text(NC_GLOBAL, "a", "text");
    static_cast<void>(f.var("v", NC_INT, {}));
    f.close();
  }
  SECTION("of a variable") {
    mov::test::ncgen::rename_hdf5_var(path, "v", long_name);
    CHECK(open_status(path) == NcStatus{LibraryStatus{NC_EHDFERR}});
  }
  SECTION("of an attribute") {
    mov::test::ncgen::rename_hdf5_att(path, "/", "a", long_name);
    std::string name;
    CHECK(inq_attname(path, name) == NC_EMAXNAME);
    CHECK(name.empty());
  }
}

TEST_CASE("netCDF-4: more unlimited dimensions than NC_MAX_DIMS",
          "[io][netcdf]") {
  const Fixtures fx;
  const auto path = fx.path("dims.nc");
  constexpr int count = NC_MAX_DIMS + 200;
  {
    Raw f{path};
    for (int i = 0; i < count; ++i) {
      static_cast<void>(f.dim(("d" + std::to_string(i)).c_str(), NC_UNLIMITED));
    }
    f.close();
  }
  const File file = open(path);
  CHECK(must(value_of(file.find_dim("d0"))).unlimited);
  CHECK(must(value_of(file.find_dim("d1223"))).unlimited);
}

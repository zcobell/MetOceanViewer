// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// detect_file: every kind of file mov::io reads is recognized by what is
// in it, with the fixtures of the earlier work packages, and never by its name.

#include <netcdf.h>

#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <ios>
#include <optional>
#include <string>
#include <string_view>
#include <variant>

#include "foreign_support.hpp"
#include "gzip_test_support.hpp"
#include "legacy_fixtures.hpp"
#include "model_fixtures.hpp"
#include "mov/io/adcirc_ascii.hpp"
#include "mov/io/adcirc_netcdf.hpp"
#include "mov/io/error.hpp"
#include "mov/io/file_type.hpp"
#include "mov/io/hwm_file.hpp"
#include "mov/io/imeds.hpp"
#include "mov/test/fixture.hpp"
#include "mov/test/scratch_dir.hpp"
#include "nc_build.hpp"
#include "nc_edit.hpp"
#include "nc_fixtures.hpp"
#include "station_nc_canonical.hpp"
#include "station_nc_support.hpp"

namespace {

using namespace mov::test::snc;  // NOLINT(google-build-using-namespace)
namespace io = mov::io;
namespace gen = mov::test::ncgen;
namespace station_nc = mov::test::station_nc;
using io::FileType;
using mov::test::fixture;
using mov::test::ScratchDir;

FileType detect(const std::filesystem::path& path) {
  const auto found = io::detect_file(path);
  REQUIRE(found.has_value());
  return io::file_type_of(*found);
}

void copy_bytes(const std::filesystem::path& from,
                const std::filesystem::path& to, std::size_t keep = SIZE_MAX) {
  const std::string bytes = mov::test::read_bytes(from);
  mov::test::write_bytes(to, std::string_view{bytes}.substr(0, keep));
}

/// The first two lines of a session (docs/phase6-design.md section 6.3).
constexpr std::string_view session_lines =
    R"({"format":"metoceanviewer-session","version":"1.0","requires":[]}
{"application":"5.0.0","saved":"2026-12-20T14:05:11Z","work":{},"view":{}}
)";

}  // namespace

TEST_CASE("detect: netCDF files by their attributes and variables",
          "[io][file_type]") {
  const ScratchDir dir;
  SECTION("a v5 station file") {
    const auto path = station_nc::write(station_nc::orthogonal(), dir.path());
    CHECK(detect(path) == FileType::station_netcdf);
    CHECK(detect(station_nc::write(station_nc::incomplete(), dir.path())) ==
          FileType::station_netcdf);
  }
  SECTION("a foreign CF timeSeries file, in every layout") {
    for (const auto kind :
         {gen::CfKind::orthogonal, gen::CfKind::incomplete,
          gen::CfKind::contiguous_ragged, gen::CfKind::indexed_ragged,
          gen::CfKind::single_station}) {
      gen::CfSpec spec;
      spec.kind = kind;
      if (kind == gen::CfKind::single_station) {
        spec.ids = {"S"};
        spec.times = {{0, 1}};
        spec.values = {{1, 2}};
      } else if (kind != gen::CfKind::orthogonal) {
        spec = mov::test::foreign::ragged(kind);
      }
      gen::make_cf(dir / "cf.nc", spec);
      CHECK(detect(dir / "cf.nc") == FileType::foreign_cf_netcdf);
    }
  }
  SECTION("a legacy v4 station file, of either dialect and numbering") {
    gen::LegacyNc spec;
    gen::LegacyStation st;
    st.name = "A";
    st.id = "A";
    st.seconds = {0};
    st.values = {1.0};
    spec.stations.push_back(st);
    gen::make_legacy_nc(dir / "legacy.nc", spec);
    CHECK(detect(dir / "legacy.nc") == FileType::legacy_station_netcdf);
    spec.write_station_id = false;
    spec.write_fileformat = false;
    gen::make_legacy_nc(dir / "legacy_b.nc", spec);
    CHECK(detect(dir / "legacy_b.nc") == FileType::legacy_station_netcdf);
    spec.width = 6;
    gen::make_legacy_nc(dir / "legacy_6.nc", spec);
    CHECK(detect(dir / "legacy_6.nc") == FileType::legacy_station_netcdf);
  }
  SECTION("ADCIRC netCDF output") {
    gen::make_adcirc_nc(dir / "fort.61.nc", gen::AdcircNc{});
    CHECK(detect(dir / "fort.61.nc") == FileType::adcirc_netcdf);
  }
  SECTION("a D-Flow FM history file") {
    gen::make_dflow_nc(dir / "his.nc", gen::DflowNc{});
    CHECK(detect(dir / "his.nc") == FileType::dflow_netcdf);
  }
  SECTION("CRMS (dialect C) is none of them") {
    gen::make_crms_nc(dir / "crms.nc");
    CHECK(detect(dir / "crms.nc") == FileType::unsupported_netcdf);
  }
  SECTION("a netCDF file of another kind") {
    gen::make_typed(dir / "typed.nc");
    CHECK(detect(dir / "typed.nc") == FileType::unsupported_netcdf);
  }
}

TEST_CASE("detect: the order of the netCDF tests", "[io][file_type]") {
  const ScratchDir dir;
  SECTION("ADCIRC output that carries CF attributes stays ADCIRC") {
    gen::make_adcirc_nc(dir / "fort.61.nc", gen::AdcircNc{});
    {
      gen::Editor edit{dir / "fort.61.nc"};
      edit.text("", "Conventions", "CF-1.6");
      edit.text("", "featureType", "timeSeries");
    }
    CHECK(detect(dir / "fort.61.nc") == FileType::adcirc_netcdf);
  }
  SECTION("a D-Flow FM file that carries CF attributes stays D-Flow") {
    gen::make_dflow_nc(dir / "his.nc", gen::DflowNc{});
    {
      gen::Editor edit{dir / "his.nc"};
      edit.text("", "Conventions", "CF-1.6");
      edit.text("", "featureType", "timeSeries");
    }
    CHECK(detect(dir / "his.nc") == FileType::dflow_netcdf);
  }
  SECTION("a v5 file without its format attribute is a foreign CF file") {
    const auto path = station_nc::write(station_nc::orthogonal(), dir.path());
    {
      gen::Editor edit{path};
      edit.remove_att("", "metoceanviewer_format");
    }
    CHECK(detect(path) == FileType::foreign_cf_netcdf);
  }
  SECTION("a file naming another format of ours says which") {
    const auto path = station_nc::write(station_nc::orthogonal(), dir.path());
    {
      gen::Editor edit{path};
      edit.text("", "metoceanviewer_format", " station-profile ");
    }
    CHECK(detect(path) == FileType::other_format_netcdf);
    const auto found = io::detect_file(path);
    REQUIRE(found.has_value());
    const auto* other = std::get_if<io::OtherFormatDetected>(&*found);
    REQUIRE(other != nullptr);
    CHECK(other->name == "station-profile");
    CHECK(io::file_type_of(*found) == FileType::other_format_netcdf);
  }
  SECTION("Conventions older than CF-1.6, CF-2, another featureType") {
    gen::make_cf(dir / "cf.nc", gen::CfSpec{});
    for (const char* conventions : {"CF-1.5", "CF-2.0", "COARDS"}) {
      {
        gen::Editor edit{dir / "cf.nc"};
        edit.text("", "Conventions", conventions);
      }
      CHECK(detect(dir / "cf.nc") == FileType::unsupported_netcdf);
    }
    {
      gen::Editor edit{dir / "cf.nc"};
      edit.text("", "Conventions", "CF-1.8");
      edit.text("", "featureType", "trajectory");
    }
    CHECK(detect(dir / "cf.nc") == FileType::unsupported_netcdf);
  }
  SECTION("the classic formats are netCDF too") {
    gen::CfSpec spec;
    spec.cmode = 0;  // CDF-1
    gen::make_cf(dir / "classic.nc", spec);
    CHECK(detect(dir / "classic.nc") == FileType::foreign_cf_netcdf);
    spec.cmode = NC_64BIT_OFFSET;
    gen::make_cf(dir / "offset64.nc", spec);
    CHECK(detect(dir / "offset64.nc") == FileType::foreign_cf_netcdf);
  }
}

TEST_CASE("detect: a session of v5, packed or unpacked", "[io][file_type]") {
  const ScratchDir dir;
  const auto file = dir / "storm.movs";
  const auto detect_bytes = [&](std::string_view bytes) {
    mov::test::write_bytes(file, bytes);
    return detect(file);
  };
  SECTION("gzip, as it is saved, and the lines themselves") {
    CHECK(detect_bytes(mov::test::gzip_of(session_lines)) == FileType::session);
    CHECK(detect_bytes(session_lines) == FileType::session);
  }
  SECTION("edited by hand: a byte order mark, CRLF, members in any order") {
    CHECK(detect_bytes("\xEF\xBB\xBF" + std::string{session_lines}) ==
          FileType::session);
    CHECK(detect_bytes("{ \"version\": \"1.0\", \"format\": "
                       "\"metoceanviewer-session\" }\r\n{}\r\n") ==
          FileType::session);
  }
  SECTION("a newer version is a session too: its reader says so") {
    CHECK(detect_bytes(mov::test::gzip_of(
              R"({"format":"metoceanviewer-session","version":"2.0",)"
              R"("requires":["tides"],"new":{"a":[1]}})"
              "\n")) == FileType::session);
  }
  SECTION("a long one, of which only the start is read") {
    // Values that do not pack well: the file is longer than what is sniffed.
    std::string text{session_lines};
    std::uint32_t value = 1;
    while (text.size() < 1'000'000) {
      value = value * 1'664'525U + 1'013'904'223U;
      text += std::to_string(value);
      text += '\n';
    }
    const std::string packed = mov::test::gzip_of(text);
    REQUIRE(packed.size() > 200'000);
    CHECK(detect_bytes(packed) == FileType::session);
    // Cut short or damaged further on: still a session, which its reader
    // calls damaged.
    CHECK(detect_bytes(std::string_view{packed}.substr(0, 100'000)) ==
          FileType::session);
    CHECK(detect_bytes(packed.substr(0, 40'000) + std::string(50'000, 'x')) ==
          FileType::session);
  }
  SECTION("a first line that ends within the 64 KiB looked at, not after") {
    // A writer keeps to 4 KiB (section 6.3).
    const auto first_line_of = [](std::size_t bytes) {
      std::string line = R"({"format":"metoceanviewer-session","x":")";
      line.append(bytes - line.size() - std::string_view{"\"}\n"}.size(), 'x');
      return line + "\"}\n";
    };
    constexpr std::size_t window = 65'536;
    const std::string within = first_line_of(window) + "{}\n";
    const std::string beyond = first_line_of(window + 1) + "{}\n";
    REQUIRE(within.find('\n') == window - 1);
    REQUIRE(beyond.find('\n') == window);
    CHECK(detect_bytes(within) == FileType::session);
    CHECK(detect_bytes(mov::test::gzip_of(within)) == FileType::session);
    CHECK(detect_bytes(beyond) == FileType::unrecognized_text);
    CHECK(detect_bytes(mov::test::gzip_of(beyond)) ==
          FileType::unrecognized_text);
  }
  SECTION("a gzip member that ends with the first line") {
    // Its reader refuses the second member; it is a session all the same.
    const std::size_t line = session_lines.find('\n') + 1;
    const std::string first = mov::test::gzip_of(session_lines.substr(0, line));
    CHECK(detect_bytes(first + mov::test::gzip_of(session_lines.substr(
                                   line))) == FileType::session);
    CHECK(detect_bytes(first) == FileType::session);
    // Without its line end it is not known to be whole.
    CHECK(detect_bytes(mov::test::gzip_of(session_lines.substr(0, line - 1))) ==
          FileType::unrecognized_text);
  }
  SECTION("a first line that is not UTF-8 is not JSON") {
    const std::string latin1 =
        "{\"format\":\"metoceanviewer-session\",\"by\":\"Andr\xE9\"}\n{}\n";
    CHECK(detect_bytes(latin1) == FileType::unrecognized_text);
    CHECK(detect_bytes(mov::test::gzip_of(latin1)) ==
          FileType::unrecognized_text);
  }
  SECTION("gzip and JSON of anything else is no session") {
    using mov::test::gzip_of;
    for (const std::string& other :
         {gzip_of("hello\n"), gzip_of(""), std::string{"\x1f\x8b"},
          std::string{"\x1f\x8b\x08 no gzip"},
          // Text formats are not read packed.
          gzip_of(mov::test::read_bytes(fixture("io/imeds/mllw_small.imeds"))),
          std::string{R"({"format":"metoceanviewer-series","version":"1.0"})"},
          std::string{R"({"format":["metoceanviewer-session"]})"},
          std::string{R"({"about":{"format":"metoceanviewer-session"}})"},
          std::string{R"(["metoceanviewer-session"])"},
          std::string{R"({"format":"metoceanviewer-session")"},
          // Only the first line says it.
          "{}\n" + std::string{session_lines}}) {
      CAPTURE(other.substr(0, 60));
      CHECK(detect_bytes(other) == FileType::unrecognized_text);
    }
  }
  SECTION("a bomb is unpacked no further than its start") {
    CHECK(detect_bytes(mov::test::gzip_of(std::string(
              std::size_t{64} << 20, '\0'))) == FileType::unrecognized_text);
  }
}

TEST_CASE("detect: a session of v4", "[io][file_type]") {
  SECTION("v4's own test files") {
    CHECK(detect(fixture("io/session/legacy_new_format.mvs")) ==
          FileType::legacy_session);
    CHECK(detect(fixture("io/session/legacy_old_format.mvs")) ==
          FileType::legacy_session);
  }
  const ScratchDir dir;
  const auto file = dir / "session.mvs";
  SECTION("without a row: v4 defined the dimension with no length") {
    {
      gen::Cdf nc{file};
      nc.var("timeseries_filename", NC_STRING, {nc.dim("ntimeseries", 0)});
    }
    CHECK(detect(file) == FileType::legacy_session);
  }
  SECTION("the dimension or the variable alone is not one") {
    {
      gen::Cdf nc{file};
      nc.var("timeseries_names", NC_STRING, {nc.dim("ntimeseries", 2)});
    }
    CHECK(detect(file) == FileType::unsupported_netcdf);
    {
      gen::Cdf nc{file};
      nc.var("timeseries_filename", NC_STRING, {nc.dim("n", 2)});
    }
    CHECK(detect(file) == FileType::unsupported_netcdf);
  }
  SECTION("the station reader names what makes it none of its files") {
    const auto read = io::inspect_station_netcdf(
        fixture("io/session/legacy_new_format.mvs"), {});
    REQUIRE_FALSE(read.has_value());
    const auto* error = std::get_if<io::FormatError>(&read.error());
    REQUIRE(error != nullptr);
    CHECK(error->code == io::FormatErrc::not_this_format);
    CHECK(error->subject == "timeseries_filename");
  }
}

TEST_CASE("detect: text files by their first lines", "[io][file_type]") {
  SECTION("IMEDS") {
    for (const char* name :
         {"mllw_small.imeds", "msl_small.imeds", "tabs.imeds", "crlf.imeds",
          "bom.imeds", "empty_station.imeds", "header_blank_source.imeds",
          "minimal_crlf_no_final_newline.imeds", "six_field.imeds",
          "header_only.imeds"}) {
      INFO(name);
      CHECK(detect(fixture(std::string{"io/imeds/"} + name)) ==
            FileType::imeds);
    }
  }
  SECTION("ADCIRC ASCII output") {
    for (const char* name :
         {"elevation_small.txt", "velocity_small.txt", "pressure_small.txt",
          "header_three_columns.txt", "legacy/fort.61", "legacy/fort.62",
          "legacy/fort.71", "legacy/fort.72"}) {
      INFO(name);
      CHECK(detect(fixture(std::string{"io/adcirc/"} + name)) ==
            FileType::adcirc_ascii);
    }
  }
  SECTION("a high-water-mark CSV") {
    for (const char* name :
         {"io/hwm/hwm_header.csv", "io/hwm/hwm_blank_line.csv",
          "io/hwm/hwm_bom_crlf.csv", "io/hwm/hwm_dry_marks.csv",
          "core/hwm/hwm_basic.csv", "core/hwm/hwm_ft.csv"}) {
      INFO(name);
      CHECK(detect(fixture(name)) == FileType::hwm_csv);
    }
  }
  SECTION("text that is none of them") {
    for (const char* name :
         {"io/text_file/plain.txt", "io/text_file/empty.txt",
          "io/text_file/with_nul.txt", "io/adcirc/legacy/stations.csv",
          "io/adcirc/stations_names.csv", "io/hwm/hwm_four_columns.csv",
          "io/hwm/hwm_header_only.csv", "io/adcirc/header_only_description.txt",
          "io/imeds/empty.imeds"}) {
      INFO(name);
      CHECK(detect(fixture(name)) == FileType::unrecognized_text);
    }
  }
  SECTION("ADCIRC ASCII output carries its header") {
    const auto found =
        io::detect_file(fixture("io/adcirc/elevation_small.txt"));
    REQUIRE(found.has_value());
    const auto* adcirc = std::get_if<io::AdcircAsciiDetected>(&*found);
    REQUIRE(adcirc != nullptr);
    const auto header = io::parse_adcirc_ascii_header(
        mov::test::read_bytes(fixture("io/adcirc/elevation_small.txt")));
    REQUIRE(header.has_value());
    CHECK(adcirc->header == *header);
    CHECK(io::file_type_of(*found) == FileType::adcirc_ascii);
  }
}

TEST_CASE("detect: the file name decides nothing", "[io][file_type]") {
  const ScratchDir dir;
  // Text under the names of every other format.
  for (const char* name : {"data.nc", "fort.61", "x.imeds", "x.csv", "noext"}) {
    copy_bytes(fixture("io/imeds/mllw_small.imeds"), dir / name);
    INFO(name);
    CHECK(detect(dir / name) == FileType::imeds);
    copy_bytes(fixture("io/adcirc/elevation_small.txt"), dir / name);
    CHECK(detect(dir / name) == FileType::adcirc_ascii);
    copy_bytes(fixture("core/hwm/hwm_basic.csv"), dir / name);
    CHECK(detect(dir / name) == FileType::hwm_csv);
  }
  // netCDF under the names of the text formats.
  const auto path = station_nc::write(station_nc::orthogonal(), dir.path());
  for (const char* name : {"x.imeds", "fort.61", "x.csv", "x.txt", "noext"}) {
    copy_bytes(path, dir / name);
    INFO(name);
    CHECK(detect(dir / name) == FileType::station_netcdf);
  }
}

TEST_CASE("detect: files it cannot call anything", "[io][file_type]") {
  const ScratchDir dir;
  SECTION("an empty file") {
    mov::test::write_bytes(dir / "empty", "");
    CHECK(detect(dir / "empty") == FileType::unrecognized_text);
  }
  SECTION("binary bytes") {
    mov::test::write_bytes(dir / "binary", std::string("\x00\x01\x02\x03"
                                                       "abc",
                                                       7));
    CHECK(detect(dir / "binary") == FileType::unrecognized_text);
  }
  SECTION("a long first line that is not any header") {
    mov::test::write_bytes(dir / "long", std::string(200000, 'x'));
    CHECK(detect(dir / "long") == FileType::unrecognized_text);
  }
  SECTION("a line that only mentions IMEDS is not the IMEDS banner") {
    mov::test::write_bytes(dir / "prose",
                           "Notes on the IMEDS format and how to read it\n"
                           "second line\nthird line\nfourth line\n");
    CHECK(detect(dir / "prose") == FileType::unrecognized_text);
    mov::test::write_bytes(dir / "banner",
                           "  % IMEDS generic format\nsecond\nthird\n");
    CHECK(detect(dir / "banner") == FileType::imeds);
  }
  SECTION("a cut prefix without a line end has no complete line") {
    // 64 KiB of one line: the cut line is dropped, nothing is left to read.
    mov::test::write_bytes(dir / "one_line",
                           "% IMEDS " + std::string(100000, 'x'));
    CHECK(detect(dir / "one_line") == FileType::unrecognized_text);
  }
  SECTION("a text file that was cut inside its last line") {
    // The sniffed prefix is 64 KiB: an IMEDS file of 1 MB is still IMEDS.
    std::string text =
        mov::test::read_bytes(fixture("io/imeds/mllw_small.imeds"));
    while (text.size() < 200000) {
      text += "2015    07    01    00    00    00    2.605\n";
    }
    mov::test::write_bytes(dir / "big.imeds", text);
    CHECK(detect(dir / "big.imeds") == FileType::imeds);
  }
}

TEST_CASE("detect: errors", "[io][file_type]") {
  const ScratchDir dir;
  SECTION("a missing file") {
    const auto type = io::detect_file(dir / "nope");
    REQUIRE_FALSE(type.has_value());
    const auto* file = std::get_if<io::FileError>(&type.error());
    REQUIRE(file != nullptr);
    CHECK(file->op == io::FileOp::open);
  }
  SECTION("a directory") {
    const auto type = io::detect_file(dir.path());
    REQUIRE_FALSE(type.has_value());
    CHECK(std::holds_alternative<io::FileError>(type.error()));
  }
  SECTION("netCDF magic bytes and nothing else") {
    for (const char* magic : {"CDF\x01", "CDF\x02", "\x89HDF\r\n\x1a\n"}) {
      mov::test::write_bytes(dir / "magic", magic);
      const auto type = io::detect_file(dir / "magic");
      REQUIRE_FALSE(type.has_value());
      CHECK(std::holds_alternative<io::NcError>(type.error()));
    }
  }
  SECTION("a netCDF-4 file cut short") {
    const auto path = station_nc::write(station_nc::orthogonal(), dir.path());
    copy_bytes(path, dir / "cut.nc", 600);
    const auto type = io::detect_file(dir / "cut.nc");
    REQUIRE_FALSE(type.has_value());
    CHECK(std::holds_alternative<io::NcError>(type.error()));
  }
  SECTION("an attribute over the limit") {
    const auto path = station_nc::write(station_nc::orthogonal(), dir.path());
    io::ReadLimits limits;
    limits.max_att_bytes = 4;  // "station-timeseries" does not fit
    const auto type = io::detect_file(path, limits);
    REQUIRE_FALSE(type.has_value());
    const auto* nc = std::get_if<io::NcError>(&type.error());
    REQUIRE(nc != nullptr);
    CHECK(nc->status == io::NcStatus{io::WrapperFault::too_large});
  }
}

TEST_CASE("detect: the tokens", "[io][file_type]") {
  CHECK(io::to_token(FileType::station_netcdf) == "station_netcdf");
  CHECK(io::to_token(FileType::foreign_cf_netcdf) == "foreign_cf_netcdf");
  CHECK(io::to_token(FileType::legacy_station_netcdf) ==
        "legacy_station_netcdf");
  CHECK(io::to_token(FileType::adcirc_netcdf) == "adcirc_netcdf");
  CHECK(io::to_token(FileType::dflow_netcdf) == "dflow_netcdf");
  CHECK(io::to_token(FileType::imeds) == "imeds");
  CHECK(io::to_token(FileType::adcirc_ascii) == "adcirc_ascii");
  CHECK(io::to_token(FileType::hwm_csv) == "hwm_csv");
  CHECK(io::to_token(FileType::session) == "session");
  CHECK(io::to_token(FileType::legacy_session) == "legacy_session");
  CHECK(io::to_token(FileType::unrecognized_text) == "unrecognized_text");
  CHECK(io::to_token(FileType::unsupported_netcdf) == "unsupported_netcdf");
  CHECK(io::to_token(FileType::other_format_netcdf) == "other_format_netcdf");
}

TEST_CASE("file_type_of names the kind of every origin and detection",
          "[io][file_type]") {
  const io::StationFileOrigin v5 =
      io::V5Origin{.version = io::station_nc_version,
                   .layout = io::StationNcLayout::orthogonal};
  const io::StationFileOrigin foreign =
      io::ForeignCfOrigin{.layout = io::CfDsgLayout::single_station,
                          .version = io::CfVersion{.major = 1, .minor = 8}};
  const io::StationFileOrigin legacy =
      io::LegacyOrigin{.fileformat = std::nullopt,
                       .has_station_ids = false,
                       .width = io::StationNumberWidth::four};
  CHECK(io::file_type_of(v5) == FileType::station_netcdf);
  CHECK(io::file_type_of(foreign) == FileType::foreign_cf_netcdf);
  CHECK(io::file_type_of(legacy) == FileType::legacy_station_netcdf);
  CHECK(io::file_type_of(io::FileDetection{FileType::imeds}) ==
        FileType::imeds);
  CHECK(io::file_type_of(io::FileDetection{io::AdcircAsciiDetected{}}) ==
        FileType::adcirc_ascii);
}

TEST_CASE("detect: a netCDF-4 file behind a user block", "[io][file_type]") {
  const ScratchDir dir;
  const auto path = station_nc::write(station_nc::orthogonal(), dir.path());
  // HDF5 looks for its signature at 0, 512, 1024, ...: bytes in front of the
  // file are a user block, and every address in the file is relative to the
  // signature.
  for (const std::size_t block : {std::size_t{512}, std::size_t{4096}}) {
    INFO(block);
    mov::test::write_bytes(
        dir / "user_block.nc",
        std::string(block, 'u') + mov::test::read_bytes(path));
    CHECK(detect(dir / "user_block.nc") == FileType::station_netcdf);
  }
  // A signature that is not at a power-of-two offset is not one.
  mov::test::write_bytes(dir / "misplaced.nc",
                         std::string(600, 'u') + mov::test::read_bytes(path));
  CHECK(detect(dir / "misplaced.nc") == FileType::unrecognized_text);
}

TEST_CASE("detect: the file is read by the reader it was sent to",
          "[io][file_type]") {
  const ScratchDir dir;
  const auto station = station_nc::write(station_nc::incomplete(), dir.path());
  REQUIRE(detect(station) == FileType::station_netcdf);
  CHECK(read_all(station).has_value());

  gen::make_cf(dir / "cf.nc", gen::CfSpec{});
  REQUIRE(detect(dir / "cf.nc") == FileType::foreign_cf_netcdf);
  CHECK(read_all(dir / "cf.nc").has_value());

  gen::LegacyNc legacy;
  gen::LegacyStation st;
  st.name = "A";
  st.seconds = {0, 60};
  st.values = {1.0, 2.0};
  legacy.stations.push_back(st);
  gen::make_legacy_nc(dir / "legacy.nc", legacy);
  REQUIRE(detect(dir / "legacy.nc") == FileType::legacy_station_netcdf);
  CHECK(read_all(dir / "legacy.nc").has_value());

  const auto imeds = fixture("io/imeds/mllw_small.imeds");
  REQUIRE(detect(imeds) == FileType::imeds);
  CHECK(io::read_imeds(imeds, {}).has_value());

  const auto hwm = fixture("core/hwm/hwm_basic.csv");
  REQUIRE(detect(hwm) == FileType::hwm_csv);
  CHECK(io::read_hwm_csv(hwm, mov::core::LengthUnit::meter, {}).has_value());
}

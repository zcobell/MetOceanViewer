// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// metocean-data convert, run in-process: every input kind to every output
// format, the usage errors only the input can reveal, strict output, the
// interrupt and a broken standard output. The expected output of each case
// is what io's own writers make of what io's own readers read, so the CLI is
// checked for wiring, not for the formats (io's tests pin those).

#include <catch2/catch_test_macros.hpp>
#include <filesystem>
#include <initializer_list>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "cli_harness.hpp"
#include "model_fixtures.hpp"
#include "mov/cli/describe.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/time.hpp"
#include "mov/io/adcirc_ascii.hpp"
#include "mov/io/adcirc_netcdf.hpp"
#include "mov/io/csv_export.hpp"
#include "mov/io/dflow.hpp"
#include "mov/io/imeds.hpp"
#include "mov/io/read_limits.hpp"
#include "mov/io/series_json.hpp"
#include "mov/io/station_netcdf.hpp"
#include "mov/test/fixture.hpp"
#include "mov/test/scratch_dir.hpp"
#include "nc_fixtures.hpp"
#include "station_nc_canonical.hpp"

#if !defined(_WIN32)
#include <sys/stat.h>
#endif

namespace {

using mov::test::arg;
using mov::test::CliHarness;
using mov::test::CliResult;
using mov::test::fixture;
using mov::test::read_bytes;
using mov::test::ScratchDir;
using mov::test::write_bytes;

bool contains(std::string_view text, std::string_view part) {
  return text.find(part) != std::string_view::npos;
}

CliResult run(const std::vector<std::string>& args) {
  return CliHarness{}.run(args);
}

mov::core::StationTable imeds_table(const std::filesystem::path& path) {
  auto read = mov::io::read_imeds(path, mov::io::ReadContext{});
  REQUIRE(read.has_value());
  return std::move(read->value.table);
}

const std::filesystem::path small_imeds = fixture("io/imeds/mllw_small.imeds");

}  // namespace

TEST_CASE("convert: IMEDS to every format", "[cli][convert]") {
  const ScratchDir dir;
  const mov::core::StationTable table = imeds_table(small_imeds);

  SECTION("CSV on standard output") {
    const CliResult r =
        run({"convert", arg(small_imeds), "-o", "-", "--format", "csv"});
    CHECK(r.code == 0);
    CHECK(r.err.empty());
    CHECK(r.out == mov::io::format_csv(table));
    CHECK(r.out.starts_with(
        "station_id,station_name,time_utc,quantity,value,status,unit,"
        "datum\r\n"));
  }
  SECTION("JSON to a file, by its extension") {
    const CliResult r =
        run({"convert", arg(small_imeds), "-o", arg(dir / "out.json")});
    CHECK(r.code == 0);
    CHECK(r.out.empty());
    CHECK(read_bytes(dir / "out.json") ==
          mov::io::format_series_json(table).value());
  }
  SECTION("IMEDS to a file, which reads back as the same table") {
    const CliResult r =
        run({"convert", arg(small_imeds), "-o", arg(dir / "out.imeds")});
    CHECK(r.code == 0);
    CHECK(read_bytes(dir / "out.imeds") ==
          mov::io::format_imeds(table).value().value);
    CHECK(imeds_table(dir / "out.imeds") == table);
  }
  SECTION("station netCDF, byte for byte what the writer makes") {
    const CliResult r =
        run({"convert", arg(small_imeds), "-o", arg(dir / "out.nc")});
    CHECK(r.code == 0);
    REQUIRE(mov::io::write_station_netcdf(dir / "direct.nc", table, {},
                                          CliHarness::fixed_now())
                .has_value());
    CHECK(read_bytes(dir / "out.nc") == read_bytes(dir / "direct.nc"));
  }
}

TEST_CASE("convert: warnings go to standard error, as text or JSON",
          "[cli][convert]") {
  const std::string unsorted = arg(fixture("io/imeds/unsorted.imeds"));
  const CliResult text =
      run({"convert", unsorted, "-o", "-", "--format", "csv"});
  CHECK(text.code == 0);
  // Paths are printed in their generic form (forward slashes on Windows).
  CHECK(contains(text.err, "metocean-data: warning: " +
                               mov::cli::printable_path(unsorted) +
                               ": rows out of time order were sorted: U1"));
  const CliResult json = run({"convert", unsorted, "-o", "-", "--format", "csv",
                              "--diagnostics", "json"});
  CHECK(contains(json.err,
                 "{\"severity\":\"warning\",\"code\":"
                 "\"warning.times_reordered\""));
  const CliResult quiet =
      run({"convert", unsorted, "-o", "-", "--format", "csv", "--quiet"});
  CHECK(quiet.code == 0);
  CHECK(quiet.err.empty());
  CHECK(quiet.out == text.out);
}

TEST_CASE("convert: ADCIRC ASCII output", "[cli][convert]") {
  const std::string fort61 = arg(fixture("io/adcirc/legacy/fort.61"));
  const std::string fort62 = arg(fixture("io/adcirc/legacy/fort.62"));
  const std::string stations = arg(fixture("io/adcirc/legacy/stations.csv"));
  const std::vector<std::string> base{"convert",
                                      fort61,
                                      "-o",
                                      "-",
                                      "--format",
                                      "csv",
                                      "--crs",
                                      "EPSG:4326",
                                      "--station-file",
                                      stations,
                                      "--kind",
                                      "elevation",
                                      "--cold-start",
                                      "2010-01-01T00:00:00Z"};

  SECTION("all stations, and two of them in a chosen order") {
    const auto expected = [&](mov::core::StationSelection selection) {
      auto read = mov::io::read_adcirc_ascii(
          fort61, stations, mov::core::Epsg::wgs84(),
          {.kind = mov::io::AdcircKind::elevation,
           .cold_start = mov::core::parse_utc_datetime("2010-01-01").value(),
           .stations = std::move(selection)},
          {});
      REQUIRE(read.has_value());
      return mov::io::format_csv(read->value);
    };
    const CliResult all = run(base);
    CHECK(all.code == 0);
    CHECK(all.out == expected(mov::core::StationSelection::all(3)));

    std::vector<std::string> two = base;
    two.insert(two.end(), {"--stations", "2,0"});
    const CliResult some = run(two);
    CHECK(some.code == 0);
    CHECK(some.out ==
          expected(mov::core::StationSelection::make({2, 0}, 3).value()));
  }
  SECTION("what the input needs and what it refuses: usage errors") {
    const std::vector<std::string> no_station_file{
        "convert",  fort61,      "-o",           "-",
        "--format", "csv",       "--crs",        "EPSG:4326",
        "--kind",   "elevation", "--cold-start", "2010-01-01"};
    const CliResult missing = run(no_station_file);
    CHECK(missing.code == 2);
    CHECK(contains(missing.err,
                   "missing --station-file: ADCIRC ASCII output "
                   "needs the station file of the run"));

    std::vector<std::string> past_the_end = base;
    past_the_end.insert(past_the_end.end(), {"--stations", "0,3"});
    const CliResult range = run(past_the_end);
    CHECK(range.code == 2);
    CHECK(contains(range.err, "invalid value '0,3' for --stations"));
    CHECK(contains(range.err, "(the file has 3 stations, 0 to 2)"));

    std::vector<std::string> wrong_kind = base;
    wrong_kind[1] = fort62;
    const CliResult kind = run(wrong_kind);
    CHECK(kind.code == 2);
    CHECK(contains(kind.err,
                   "invalid value 'elevation' for --kind: the file "
                   "has 2 value columns per station: velocity or "
                   "wind"));

    std::vector<std::string> with_variable = base;
    with_variable.insert(with_variable.end(), {"--variable", "zeta"});
    const CliResult refused = run(with_variable);
    CHECK(refused.code == 2);
    CHECK(contains(refused.err,
                   "--variable does not apply: the input is "
                   "ADCIRC ASCII output"));
  }
  SECTION(
      "velocity holds two columns, which IMEDS cannot: a failure that "
      "leaves the target as it was") {
    const ScratchDir dir;
    write_bytes(dir / "out.imeds", "precious");
    const CliResult r =
        run({"convert", fort62, "-o", arg(dir / "out.imeds"), "--crs",
             "EPSG:4326", "--station-file", stations, "--kind", "velocity",
             "--cold-start", "2010-01-01"});
    CHECK(r.code == 1);
    CHECK(contains(r.err, "wrong number of value columns"));
    CHECK(read_bytes(dir / "out.imeds") == "precious");
    CHECK(mov::test::entry_names(dir.path()) ==
          std::vector<std::string>{"out.imeds"});
  }
}

TEST_CASE("convert: ADCIRC netCDF output", "[cli][convert]") {
  const ScratchDir dir;
  mov::test::ncgen::AdcircNc spec;
  spec.station_names = {"A", "B", "C"};
  mov::test::ncgen::make_adcirc_nc(dir / "fort.61.nc", spec);
  const std::string input = arg(dir / "fort.61.nc");
  const auto expected = mov::io::read_adcirc_netcdf(
      dir / "fort.61.nc",
      {.kind = mov::io::AdcircKind::elevation,
       .cold_start = std::nullopt,
       .crs = mov::core::Epsg::wgs84(),
       .stations = mov::core::StationSelection::make({1}, 3).value()},
      {});
  REQUIRE(expected.has_value());

  const CliResult r = run({"convert", input, "-o", "-", "--format", "json",
                           "--crs", "EPSG:4326", "--stations", "1"});
  CHECK(r.code == 0);
  CHECK(r.out == mov::io::format_series_json(expected->value).value());
  // No cold start: the epoch of time:units, said once.
  CHECK(contains(r.err, "no cold start given"));

  const CliResult no_crs =
      run({"convert", input, "-o", "-", "--format", "json"});
  CHECK(no_crs.code == 2);
  CHECK(contains(no_crs.err,
                 "missing --crs: ADCIRC netCDF output needs the "
                 "CRS of the station coordinates"));
}

TEST_CASE("convert: --station-axes settles what the file does not say",
          "[cli][convert]") {
  // A serial run without a centre: 41 north, 72 west, the latitude in `x`.
  const ScratchDir dir;
  mov::test::ncgen::AdcircNc spec;
  spec.stations = 1;
  spec.ics = 2;
  spec.x = {41.0};
  spec.y = {-72.0};
  mov::test::ncgen::make_adcirc_nc(dir / "fort.61.nc", spec);
  const std::vector<std::string> base{"convert",      arg(dir / "fort.61.nc"),
                                      "-o",           "-",
                                      "--format",     "json",
                                      "--crs",        "EPSG:4326",
                                      "--cold-start", "2010-01-01"};
  const CliResult asked = run(base);
  CHECK(asked.code == 0);
  CHECK(contains(asked.err, "--station-axes"));

  std::vector<std::string> told = base;
  told.insert(told.end(), {"--station-axes", "exchanged"});
  const CliResult answered = run(told);
  CHECK(answered.code == 0);
  CHECK(answered.err.empty());
  CHECK(answered.out != asked.out);

  told.back() = "as-written";
  const CliResult kept = run(told);
  CHECK(kept.err.empty());
  CHECK(kept.out == asked.out);
}

TEST_CASE("convert: D-Flow FM history files", "[cli][convert]") {
  const ScratchDir dir;
  mov::test::ncgen::DflowNc spec;
  spec.layers = 2;
  spec.vars.resize(2);
  spec.vars[0].name = "waterlevel";
  spec.vars[0].units = "m";
  spec.vars[1].name = "salinity";
  spec.vars[1].shape = 1;
  spec.vars[1].units = "1e-3";
  mov::test::ncgen::make_dflow_nc(dir / "his.nc", spec);
  const std::string input = arg(dir / "his.nc");
  const std::vector<std::string> base{"convert",  input, "-o",    "-",
                                      "--format", "csv", "--crs", "EPSG:4326"};
  const auto with = [&](std::initializer_list<std::string> more) {
    std::vector<std::string> args = base;
    args.insert(args.end(), more);
    return run(args);
  };

  const CliResult flat = with({"--variable", "waterlevel"});
  CHECK(flat.code == 0);
  CHECK(contains(flat.out, ",water_level,"));

  const CliResult layered = with({"--variable", "salinity", "--layer", "2"});
  CHECK(layered.code == 0);

  const CliResult no_variable = with({});
  CHECK(no_variable.code == 2);
  CHECK(contains(no_variable.err, "missing --variable"));

  const CliResult unknown = with({"--variable", "zeta"});
  CHECK(unknown.code == 2);
  CHECK(contains(unknown.err,
                 "invalid value 'zeta' for --variable: the file "
                 "has: waterlevel, salinity"));

  const CliResult no_layer = with({"--variable", "salinity"});
  CHECK(no_layer.code == 2);
  CHECK(contains(no_layer.err, "missing --layer: 'salinity' has 2 layers"));

  const CliResult past = with({"--variable", "salinity", "--layer", "3"});
  CHECK(past.code == 2);
  CHECK(contains(past.err, "'salinity' has layers 1 to 2"));

  const CliResult flat_layer =
      with({"--variable", "waterlevel", "--layer", "1"});
  CHECK(flat_layer.code == 2);
  CHECK(contains(flat_layer.err,
                 "--layer does not apply: 'waterlevel' has "
                 "no layers"));
}

TEST_CASE("convert: station netCDF in, every station or some",
          "[cli][convert]") {
  const ScratchDir dir;
  const auto canonical = mov::test::station_nc::orthogonal();
  const std::filesystem::path input =
      mov::test::station_nc::write(canonical, dir.path());
  const CliResult all =
      run({"convert", arg(input), "-o", "-", "--format", "csv"});
  CHECK(all.code == 0);
  CHECK(all.out == mov::io::format_csv(canonical.table));

  const CliResult second = run(
      {"convert", arg(input), "-o", "-", "--format", "csv", "--stations", "1"});
  CHECK(second.code == 0);
  CHECK(second.out.size() < all.out.size());

  const CliResult crs = run({"convert", arg(input), "-o", "-", "--format",
                             "csv", "--crs", "EPSG:4326"});
  CHECK(crs.code == 2);
  CHECK(contains(crs.err,
                 "--crs does not apply: the input is station "
                 "netCDF"));
}

TEST_CASE("convert: daily station netCDF in, to every format that holds days",
          "[cli][convert]") {
  const ScratchDir dir;
  const auto canonical = mov::test::station_nc::daily_orthogonal();
  const std::filesystem::path input =
      mov::test::station_nc::write(canonical, dir.path());
  const auto read = mov::io::read_daily_station_netcdf(
      input, mov::io::AllStations{}, mov::io::ReadContext{});
  REQUIRE(read.has_value());
  const std::vector<mov::io::DailyAtStation>& days = read->value.stations;

  const CliResult csv =
      run({"convert", arg(input), "-o", "-", "--format", "csv"});
  CHECK(csv.code == 0);
  CHECK(csv.out == mov::io::format_csv(days));
  CHECK(csv.out.starts_with("station_id,station_name,date,"));

  const CliResult json =
      run({"convert", arg(input), "-o", arg(dir / "days.json")});
  CHECK(json.code == 0);
  CHECK(read_bytes(dir / "days.json") ==
        mov::io::format_series_json(days).value());

  const CliResult nc = run({"convert", arg(input), "-o", arg(dir / "days.nc")});
  CHECK(nc.code == 0);
  REQUIRE(mov::io::write_station_netcdf(dir / "direct.nc", days, {},
                                        CliHarness::fixed_now())
              .has_value());
  CHECK(read_bytes(dir / "days.nc") == read_bytes(dir / "direct.nc"));

  const CliResult second = run(
      {"convert", arg(input), "-o", "-", "--format", "csv", "--stations", "1"});
  CHECK(second.code == 0);
  CHECK(second.out.size() < csv.out.size());

  // IMEDS rows are instants: refused before any data is read.
  for (const std::vector<std::string>& to_imeds :
       {std::vector<std::string>{"convert", arg(input), "-o",
                                 arg(dir / "days.imeds")},
        std::vector<std::string>{"convert", arg(input), "-o", "-", "--format",
                                 "imeds"}}) {
    const CliResult imeds = run(to_imeds);
    CHECK(imeds.code == 2);
    CHECK(contains(imeds.err,
                   "IMEDS rows are instants and the input holds "
                   "daily values"));
  }
  CHECK(not std::filesystem::exists(dir / "days.imeds"));
}

TEST_CASE("convert: inputs it does not convert", "[cli][convert]") {
  const ScratchDir dir;
  SECTION("a missing file") {
    const CliResult r =
        run({"convert", arg(dir / "none.imeds"), "-o", "-", "--format", "csv"});
    CHECK(r.code == 1);
    CHECK(contains(r.err, "metocean-data: error: cannot open"));
    CHECK(r.out.empty());
  }
  SECTION("text no reader recognizes") {
    write_bytes(dir / "notes.txt", "hello\nworld\n");
    const CliResult r =
        run({"convert", arg(dir / "notes.txt"), "-o", "-", "--format", "csv"});
    CHECK(r.code == 1);
    CHECK(contains(r.err,
                   "not a file of this format: no reader recognizes it "
                   "(unrecognized_text)"));
  }
  SECTION("a netCDF file of no convention the readers know") {
    mov::test::ncgen::make_typed(dir / "typed.nc");
    const CliResult r =
        run({"convert", arg(dir / "typed.nc"), "-o", "-", "--format", "csv"});
    CHECK(r.code == 1);
    CHECK(contains(r.err, "(unsupported_netcdf)"));
  }
  SECTION("a high-water-mark file belongs to hwm-stats") {
    const CliResult r = run({"convert", arg(fixture("core/hwm/hwm_basic.csv")),
                             "-o", "-", "--format", "csv"});
    CHECK(r.code == 2);
    CHECK(contains(r.err, "use 'metocean-data hwm-stats'"));
  }
  SECTION("a session belongs to the application, whatever the options") {
    write_bytes(dir / "storm.movs",
                R"({"format":"metoceanviewer-session","version":"1.0"})"
                "\n");
    write_bytes(dir / "out.csv", "precious");
    for (const std::vector<std::string>& options :
         {std::vector<std::string>{},
          std::vector<std::string>{"--crs", "EPSG:4326"}}) {
      std::vector<std::string> args{"convert", arg(dir / "storm.movs"), "-o",
                                    arg(dir / "out.csv")};
      args.insert(args.end(), options.begin(), options.end());
      const CliResult r = run(args);
      CHECK(r.code == 2);
      CHECK(contains(r.err,
                     "the input is a session, which the MetOceanViewer "
                     "application opens"));
    }
    CHECK(read_bytes(dir / "out.csv") == "precious");
  }
  SECTION("a session of v4 belongs to v4, and its files to convert") {
    const CliResult r =
        run({"convert", arg(fixture("io/session/legacy_new_format.mvs")), "-o",
             "-", "--format", "csv"});
    CHECK(r.code == 2);
    CHECK(r.out.empty());
    CHECK(contains(r.err, "the input is a session of MetOceanViewer 4"));
    CHECK(contains(r.err, "only the paths of its files: convert those"));
  }
  SECTION("a broken IMEDS file: the target is left as it was") {
    write_bytes(dir / "out.csv", "precious");
    const CliResult r =
        run({"convert", arg(fixture("io/imeds/bad_number.imeds")), "-o",
             arg(dir / "out.csv")});
    CHECK(r.code == 1);
    CHECK(contains(r.err, "not a number"));
    CHECK(read_bytes(dir / "out.csv") == "precious");
  }
  SECTION(
      "an IMEDS file without stations has no data: exit 3, nothing "
      "written") {
    const CliResult r =
        run({"convert", arg(fixture("io/imeds/header_only.imeds")), "-o",
             arg(dir / "out.csv")});
    CHECK(r.code == 3);
    CHECK(contains(r.err, "no samples: nothing written"));
    CHECK(not std::filesystem::exists(dir / "out.csv"));
  }
}

TEST_CASE("convert: an interrupt leaves the output uncommitted (130)",
          "[cli][convert]") {
  const ScratchDir dir;
  const CliHarness interrupted = CliHarness{}.interrupted();
  write_bytes(dir / "out.csv", "precious");
  for (const std::string_view target : {"out.csv", "new.json", "new.nc"}) {
    CAPTURE(target);
    const CliResult r =
        interrupted.run({"convert", arg(small_imeds), "-o", arg(dir / target)});
    CHECK(r.code == 130);
  }
  CHECK(read_bytes(dir / "out.csv") == "precious");
  CHECK(mov::test::entry_names(dir.path()) ==
        std::vector<std::string>{"out.csv"});
  const CliResult to_stdout = interrupted.run(
      {"convert", arg(small_imeds), "-o", "-", "--format", "csv"});
  CHECK(to_stdout.code == 130);
  CHECK(to_stdout.out.empty());
}

TEST_CASE(
    "convert: the commit decides; 130 always means the target is "
    "untouched",
    "[cli][convert]") {
  const mov::core::StationTable table = imeds_table(small_imeds);
  for (const std::string_view name : {"out.csv", "out.nc"}) {
    CAPTURE(name);
    SECTION("an interrupt after the commit: the run has succeeded") {
      const ScratchDir dir;
      const std::filesystem::path target = dir / name;
      // The flag goes up the moment the file is in place.
      const CliResult r =
          CliHarness{}
              .interrupt_when([&] { return std::filesystem::exists(target); })
              .run({"convert", arg(small_imeds), "-o", arg(target)});
      CHECK(r.code == 0);
      CHECK(std::filesystem::exists(target));
    }
    SECTION(
        "an interrupt at every poll in turn: 0 and a whole file, or 130 "
        "and none") {
      bool saw_success = false;
      bool saw_interrupt = false;
      for (int polls = 0; polls < 12; ++polls) {
        CAPTURE(polls);
        const ScratchDir dir;
        const std::filesystem::path target = dir / name;
        int seen = 0;
        const CliResult r =
            CliHarness{}
                .interrupt_when([&] { return ++seen > polls; })
                .run({"convert", arg(small_imeds), "-o", arg(target)});
        if (r.code == 0) {
          saw_success = true;
          REQUIRE(std::filesystem::exists(target));
          if (name == "out.csv") {
            CHECK(read_bytes(target) == mov::io::format_csv(table));
          }
        } else {
          saw_interrupt = true;
          CHECK(r.code == 130);
          CHECK(mov::test::entry_names(dir.path()).empty());
        }
      }
      CHECK(saw_success);
      CHECK(saw_interrupt);
    }
  }
}

TEST_CASE("convert: an existing target must be a regular file",
          "[cli][convert]") {
  const ScratchDir dir;
  std::filesystem::create_directory(dir / "a_directory.csv");
  const CliResult directory =
      run({"convert", arg(small_imeds), "-o", arg(dir / "a_directory.csv")});
  CHECK(directory.code == 2);
  CHECK(contains(directory.err,
                 "not a regular file; use -o - for standard output"));
#if !defined(_WIN32)
  // A FIFO: the atomic write would replace it, or a reader would block.
  REQUIRE(mkfifo((dir / "fifo.csv").c_str(), 0600) == 0);
  const CliResult fifo =
      run({"convert", arg(small_imeds), "-o", arg(dir / "fifo.csv")});
  CHECK(fifo.code == 2);
  CHECK(contains(fifo.err, "not a regular file"));
  CHECK(std::filesystem::is_fifo(dir / "fifo.csv"));
  // A symbolic link to a regular file is that file: the link stays.
  write_bytes(dir / "real.csv", "precious");
  std::filesystem::create_symlink(dir / "real.csv", dir / "link.csv");
  const CliResult link =
      run({"convert", arg(small_imeds), "-o", arg(dir / "link.csv")});
  CHECK(link.code == 0);
  CHECK(std::filesystem::is_symlink(dir / "link.csv"));
  CHECK(read_bytes(dir / "real.csv") ==
        run({"convert", arg(small_imeds), "-o", "-", "--format", "csv"}).out);
#endif
}

TEST_CASE("convert: a reader that went away is not a failure",
          "[cli][convert]") {
  const CliResult gone =
      CliHarness{}
          .stdout_fails(std::errc::broken_pipe)
          .run({"convert", arg(small_imeds), "-o", "-", "--format", "csv"});
  CHECK(gone.code == 0);
  CHECK(gone.err.empty());
  const CliResult full =
      CliHarness{}
          .stdout_fails(std::errc::no_space_on_device)
          .run({"convert", arg(small_imeds), "-o", "-", "--format", "csv"});
  CHECK(full.code == 1);
  CHECK(contains(full.err,
                 "metocean-data: error: cannot write standard "
                 "output"));
}

TEST_CASE("help and version go to standard output", "[cli][run]") {
  const CliResult help = run({"--help"});
  CHECK(help.code == 0);
  CHECK(help.out.starts_with("Usage: metocean-data <command> [options]"));
  CHECK(run({"convert", "-h"})
            .out.starts_with("Usage: metocean-data convert IN -o OUT"));
  CHECK(run({"hwm-stats", "--help"})
            .out.starts_with("Usage: metocean-data hwm-stats FILE"));
  const CliResult version = run({"--version"});
  CHECK(version.code == 0);
  CHECK(version.out.starts_with("metocean-data 5."));
  const CliResult usage = run({"convert", "--diagnostics=json", "--bogus"});
  CHECK(usage.code == 2);
  CHECK(
      usage.err.starts_with("{\"severity\":\"error\",\"code\":"
                            "\"usage.unknown_option\""));
}

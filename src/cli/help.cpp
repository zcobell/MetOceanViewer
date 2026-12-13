// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include <format>
#include <string>
#include <string_view>
#include <utility>

#include "command_result.hpp"
#include "mov/cli/command.hpp"
#include "mov/core/version.hpp"

namespace mov::cli {

namespace {

constexpr std::string_view general_help =
    R"(Usage: metocean-data <command> [options]
       metocean-data --help | --version

Commands:
  convert     convert a station series file to station netCDF, IMEDS, CSV
              or JSON
  hwm-stats   statistics of a model against high-water marks

Run 'metocean-data <command> --help' for a command's options.

Options of every command:
  --diagnostics text|json   errors and warnings on standard error as text
                            (default) or one JSON object per line
  --quiet                   no warnings (errors are always shown)
  -h, --help                this help

Exit codes: 0 success, 1 failure, 2 usage error, 3 no data, 4 partial
result, 130 interrupted.
)";

constexpr std::string_view convert_help =
    R"(Usage: metocean-data convert IN -o OUT [options]

Reads IN, whatever its kind (station netCDF of v5, CF or v4; ADCIRC netCDF or
ASCII station output; a D-Flow FM history file; IMEDS), and writes its
stations to OUT. The kind of IN is read from its content, never its name.
OUT is written atomically: on any failure it is left as it was.

Output:
  -o, --output OUT|-        the file to write, or - for standard output
  --format netcdf|imeds|csv|json
                            the format; by default from the extension of OUT
                            (.nc, .imeds, .csv, .json). Standard output takes
                            imeds, csv or json only.

Input options (each applies to some kinds of input; elsewhere it is an
error):
  --stations all|I,J,...    model output and station netCDF: the stations to
                            read, by 0-based index, in that order (default:
                            all)
  --crs EPSG:N              model output: the CRS of the station coordinates
                            (required; EPSG:4326 for longitude and latitude)
  --cold-start T            ADCIRC: the start of the run, an ISO 8601 UTC time
                            such as 2026-09-01T00:00:00Z (required for ASCII;
                            for netCDF it replaces the epoch of time:units)
  --station-file F          ADCIRC ASCII: the run's station file (required)
  --kind elevation|velocity|pressure|wind
                            ADCIRC: which output the file is (required for
                            ASCII: fort.61, 62, 71, 72; netCDF: the first the
                            file has)
  --variable NAME           D-Flow FM: the variable, by its name in the file
                            or a derived one (wind_speed, 2D_current_speed,
                            ...) (required)
  --layer N                 D-Flow FM: the layer of a layered variable, from 1
)";

constexpr std::string_view hwm_stats_help =
    R"(Usage: metocean-data hwm-stats FILE --units ft|m [options]

Statistics of a model against surveyed high-water marks. FILE has one mark
per line: lon, lat, ground, observed, modeled[, difference]. A modeled value
at or below -999 is dry and left out.

  --units ft|m              the unit of the file's elevations (required);
                            the report's lengths are in it
  --through-origin          fit modeled = slope * observed (default: with an
                            intercept); R2 is then the uncentred one
  --breaks B1,...,B7        the seven error class breaks, in --units
                            (default: -5,-3.5,-1.5,0,1.5,3.5,5 ft or
                            -1.5,-1,-0.5,0,0.5,1,1.5 m)
  --format text|json        the report's format (default: text)

The standard deviation of the error divides by n - 1 (MetOceanHWMStats
divided by n).
)";

}  // namespace

std::string help_text(HelpTopic topic) {
  switch (topic) {
    case HelpTopic::general:
      return std::string{general_help};
    case HelpTopic::convert:
      return std::string{convert_help};
    case HelpTopic::hwm_stats:
      return std::string{hwm_stats_help};
  }
  std::unreachable();  // the switch is total
}

std::string version_text() {
  return std::format("metocean-data {}\n", core::version());
}

}  // namespace mov::cli

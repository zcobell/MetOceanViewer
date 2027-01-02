// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include <format>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "commands.hpp"
#include "mov/cli/command.hpp"
#include "mov/cli/network_command.hpp"
#include "mov/core/joined.hpp"
#include "mov/core/provider/network.hpp"
#include "mov/core/provider/networks.hpp"
#include "mov/core/provider/station_type.hpp"
#include "mov/core/type_list.hpp"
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
  fetch       fetch station data from a gauge network
  stations    list, show or build the station catalogs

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
  --station-axes automatic|as-written|exchanged
                            ADCIRC netCDF: whether the file has longitude and
                            latitude exchanged, as serial runs write them
                            (default: automatic, which warns when it is not
                            certain)
  --cold-start T            ADCIRC: the start of the run, an ISO 8601 UTC time
                            such as 2026-09-01T00:00:00Z (required for ASCII;
                            for netCDF it replaces the epoch of time:units)
  --station-file F          ADCIRC ASCII: the run's station file (required)
  --kind elevation|velocity|pressure|wind|ice|water-level-correction
                            ADCIRC: which output the file is (required for
                            ASCII: fort.61, 62, 71, 72, 91,
                            dynamicWaterlevelCorrection.61; netCDF: the first
                            the file has)
  --variable NAME           D-Flow FM: the variable, by its name in the file
                            or a derived one (wind_speed, 2D_current_speed,
                            ...) (required)
  --layer N                 D-Flow FM: the layer of a layered variable, from 1
)";

constexpr std::string_view hwm_stats_help =
    R"(Usage: metocean-data hwm-stats FILE --units ft|m [options]

Statistics of a model against surveyed high-water marks. FILE has one mark
per line: lon, lat, ground, observed, modeled[, difference[, distance]], the
last as ADCIRCModules writes it. A modeled value at or below -999 is dry and
left out.

  --units ft|m              the unit of the file's elevations (required);
                            the report's lengths are in it
  --with-intercept          fit modeled = slope * observed + intercept
                            (default: slope * observed, whose R2 is the
                            uncentred one)
  --breaks B1,...,B7        the seven error class breaks, in --units
                            (default: -5,-3.5,-1.5,0,1.5,3.5,5 ft or
                            -1.5,-1,-0.5,0,0.5,1,1.5 m)
  --format text|json        the report's format (default: text)

The standard deviation of the error divides by n - 1 (MetOceanHWMStats
divided by n).
)";

constexpr std::string_view fetch_help =
    R"(Usage: metocean-data fetch NETWORK SELECTION --start T --end T
                           -o OUT|- [options]

NETWORK is {}.

Fetches station data and writes it to OUT (as convert does: station netCDF,
IMEDS, CSV or JSON, by --format or the extension). OUT is written only when
the run succeeds (with --partial, when anything succeeded).

Selection (one of):
  --station ID[,ID...]      these stations; each must be in the catalog and
                            offer the request, or it is a usage error
  --stations-file F         the ids in F, one per line ('#' comments)
  --bbox W,S,E,N            the stations in the box that offer the request
                            (W < E: a box cannot cross the 180th meridian)
  --near LON,LAT[,KM]       the nearest station that offers the request
                            (within KM kilometers)
  --type T[,T...]           with --bbox or --near: only the stations of any
                            of these types (default: every type; the
                            types of 'stations --help')

Times: --start T --end T, ISO 8601 UTC such as 2026-09-01T00:00:00Z; the end
is exclusive. With --daily (USGS): dates YYYY-MM-DD.

coops:
  --product NAME            water_level, predictions, observed_vs_predicted,
                            air_temperature, water_temperature,
                            air_pressure, humidity, conductivity, salinity,
                            visibility, wind_speed, wind_direction,
                            wind_gust, air_gap
  --interval I              water_level 6m|1h|1m; predictions
                            6m|1h|1m|5m|10m|15m|30m; the others 6m|1h; the
                            first is the default; air_gap has none
  --datum NAME              required for water_level, predictions and
                            observed_vs_predicted: mhhw, mhw, mtl, msl,
                            mlw, mllw, navd88, stnd, igld85
usgs:
  --parameter CODE          a 5-digit parameter code (00060 discharge,
                            00065 gage height, ...)
  --series ID               or one time series by its id
  --sublocation NAME        with --parameter: which of the site's sensors
  --daily                   daily values (calendar days)
  --statistic S             with --daily --parameter (required): mean, min,
                            max or a 5-digit code
ndbc:
  --column C[,C...]         standard-met columns (WSPD, WDIR, GST, WVHT,
                            DPD, APD, MWD, PRES, ATMP, WTMP, DEWP, VIS,
                            PTDY, TIDE); default: every column
the other networks ({}):
  --series KEY[,KEY...]     the station's series, by the keys that 'stations
                            show' lists (default: its first)
  --datum NAME              the heights on this datum, one that 'stations show'
                            lists (default: as the network gives them)

Run:
  --catalog FILE            the station catalog to select from (default: the
                            one compiled in, or its newer cache)
  --partial                 keep what succeeded: a failed window or station
                            is a warning, and the exit code is 4
  --timeout SECONDS         each station's fetch fails past this
  --dry-run                 print the planned requests; no network, nothing
                            written
  --progress[=WHEN]         print "fetch: n of m requests" lines to standard
                            error: always, never, or auto (the default for a
                            bare --progress): only on a terminal. The total
                            grows as stations start; --quiet does not hide
                            the lines
  --api-key-file FILE       usgs: the API key (else MOV_USGS_API_KEY); the
                            file must be its owner's alone (chmod 600)
  --max-samples N           refuse a plan estimated above N samples
                            (default 33554432)
  -o, --output OUT|-        the file to write, or - for standard output
  --format netcdf|imeds|csv|json
  --units metric|english    convert every series: metric m, m/s, hPa, degC,
                            m3/s; english ft, kt, mb, degF, ft3/s
                            (visibility nmi); conductivity, salinity,
                            humidity, directions and periods stay as they
                            are. Default: the provider's units. Station
                            netCDF is always metric.
)";

constexpr std::string_view stations_help =
    R"(Usage: metocean-data stations list  --provider P [SELECTION]
                                    [--type T[,T...]]
                                    [--format text|csv|json]
       metocean-data stations show  --provider P --station ID
                                    [--format text|csv|json]
       metocean-data stations build --provider P -o FILE|-
       metocean-data stations networks

P is {}.

  list      the catalog's stations (all, or --station, --stations-file,
            --bbox or --near), with their types
  show      one station, its types and what it offers
  build     the provider's catalog from its station lists, written as a
            catalog file (the format of data/stations/*.json)
  networks  the networks: each one's word, and the token that names its
            catalog's file

  --type T[,T...]           list: only the stations of any of these types
                            (default: every type). coops: water_level,
                            met, air_gap, predictions (tide predictions
                            only, no gauge); usgs: stream; ndbc: buoy,
                            fixed{}.
                            A name, or the whole token: noaa_coops.met
  --catalog FILE            list, show: read this catalog instead of the one
                            compiled in (or its newer cache)
  --partial                 build: keep a build that lost some of its
                            requests (exit 4); without it such a build fails
  --timeout SECONDS         build: the build fails past this
  --api-key-file FILE       build (usgs): the API key (else
                            MOV_USGS_API_KEY)
)";

/// The words of the plain gauge networks.
std::string gauge_words() {
  std::vector<std::string_view> words;
  core::for_each_type(core::Networks{}, [&words]<class P>() {
    if constexpr (core::PlainGauge<P>) {
      words.push_back(network_word(P::source));
    }
  });
  return core::joined(words, ", ");
}

/// The station types of the plain gauge networks, each network on a line.
std::string gauge_types() {
  std::string lines;
  core::for_each_type(core::Networks{}, [&lines]<class P>() {
    if constexpr (core::PlainGauge<P>) {
      lines +=
          std::format(";\n{:28}{}: {}", "", network_word(P::source),
                      core::joined(core::station_types_of<P>() |
                                       std::views::transform(&core::name_of),
                                   ", "));
    }
  });
  return lines;
}

}  // namespace

std::string help_text(HelpTopic topic) {
  switch (topic) {
    case HelpTopic::general:
      return std::string{general_help};
    case HelpTopic::convert:
      return std::string{convert_help};
    case HelpTopic::hwm_stats:
      return std::string{hwm_stats_help};
    case HelpTopic::fetch:
      return std::format(fetch_help, network_choices(), gauge_words());
    case HelpTopic::stations:
      return std::format(stations_help, network_choices(), gauge_types());
  }
  std::unreachable();  // the switch is total
}

std::string version_text() {
  return std::format("metocean-data {}\n", core::version());
}

}  // namespace mov::cli

# Station output of real ADCIRC runs

These files are from the
[ADCIRC test suite](https://github.com/adcirc/adcirc-testsuite), commit
`9930df56913fcc34455c7195e84655eabefc60a5` (2025-10-14), each from
`adcirc/adcirc_<folder>/control/`. They are unchanged, and are here with the
permission of this repository's owner. The suite states no license of its own.

| File | For |
|---|---|
| `subgrid-serial/fort.61.nc` | elevation; latitudes in `x` beyond doubt; dry stations; names with commas; `UTC` in the time units; netCDF-3 |
| `subgrid-serial/fort.62.nc` | velocity of the same run, with fill in both components |
| `nws30_wlcorrection/fort.71.nc` | pressure; serial run whose exchanged axes only the centre of the projection tells |
| `nws30_wlcorrection-parallel/fort.72.nc` | wind; the same stations from a parallel run, axes as named |
| `nws30_wlcorrection-parallel/dynamicWaterlevelCorrection.61.nc` | the water level correction |
| `apes/fort.61`, `.62`, `.71`, `.72` | ASCII output: elevation, velocity, pressure, wind |

`tests/io/test_adcirc_real.cpp` reads them. The positions it expects are typed
from each run's `fort.15` and the values from `ncdump`, not from our readers.
`../parse_adcirc_ascii/apes_fort*` are the four ASCII files again, each behind
the three bytes that the fuzz target reads first.

A file added here must have no personal data in it: read all its attributes
first (`ncdump -h`), `contact`, `host` and `institution` above all.

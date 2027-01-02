# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 Zach Cobell

# mov_io: Qt-free file readers/writers and wire formats on top of mov_core,
# netCDF-C, PROJ, nlohmann/json and zlib.

find_package(netCDF CONFIG REQUIRED)
# Under netCDF-C, and asked itself in one place (netcdf/image.cpp).
find_package(hdf5 CONFIG REQUIRED)
if(TARGET hdf5::hdf5-shared)
    set(mov_io_hdf5 hdf5::hdf5-shared)
else()
    set(mov_io_hdf5 hdf5::hdf5-static)
endif()
# PROJ is a private dependency: no PROJ header is public, and core never
# sees another CRS (readers project to WGS 84 at the read boundary).
# vcpkg builds it without network (curl) and TIFF-grid support. No path of the
# build is compiled in: the application tells mov::io where proj.db is
# (set_projection_data_dir), or $MOV_PROJ_DATA does.
find_package(PROJ CONFIG REQUIRED)
# PROJ's exported target names the system libraries as raw flags
# ($<LINK_ONLY:-lm>, $<LINK_ONLY:-ldl>), where HDF5 and SQLite name them as
# libraries (m, dl). CMake de-duplicates libraries but never flags, so every
# link line held -lm and -ldl twice, and Apple's ld warned "ignoring
# duplicate libraries". Named as libraries, they are de-duplicated (CMP0156).
get_target_property(mov_proj_interface PROJ::proj INTERFACE_LINK_LIBRARIES)
if(mov_proj_interface)
    string(REGEX REPLACE "<LINK_ONLY:-l([A-Za-z0-9_]+)>" "<LINK_ONLY:\\1>" mov_proj_interface "${mov_proj_interface}")
    set_target_properties(PROJ::proj PROPERTIES INTERFACE_LINK_LIBRARIES "${mov_proj_interface}")
endif()
unset(mov_proj_interface)
# nlohmann/json (the harmonics file, the provider bodies) and zlib (gunzip):
# private too, included only by src/io/json/ and src/io/gzip.cpp
# (the third_party_include_gate test checks it).
find_package(nlohmann_json CONFIG REQUIRED)
find_package(ZLIB REQUIRED)
# proj.db in that PROJ install (vcpkg: share/proj), which the application
# ships (cmake/Packaging.cmake) and the projection tests point mov::io at.
find_file(MOV_PROJ_DB proj.db PATHS "${PROJ_DIR}" "${PROJ_DIR}/.." NO_DEFAULT_PATH)

# The netCDF wrapper lives in netcdf/: the only sources that include
# <netcdf.h> or <hdf5.h> (the netcdf_include_gate test checks it).
mov_add_module(
    io
    SOURCES
        atomic_file.cpp
        cf_time.cpp
        error.cpp
        input_file.cpp
        key_file.cpp
        line_source.cpp
        part.cpp
        netcdf/attribute.cpp
        netcdf/blocks.cpp
        netcdf/file.cpp
        netcdf/image.cpp
        netcdf/library.cpp
        netcdf/masking.cpp
        netcdf/path.cpp
        netcdf/read.cpp
        netcdf/write.cpp
        projection.cpp
        reporting.cpp
        text.cpp
        text_file.cpp
        warning.cpp
    PUBLIC_LINK mov::core
    PRIVATE_LINK netCDF::netcdf ${mov_io_hdf5} PROJ::proj nlohmann_json::nlohmann_json ZLIB::ZLIB
)
# No implicit json -> T conversions: a value is read only through the
# non-throwing is_*/get_ptr accessors (docs/harmonics-engine.md §6.2), and
# an implicit conversion would throw on the wrong type and hide such reads
# from review. Private: no public io header names nlohmann.
target_compile_definitions(mov_io PRIVATE JSON_USE_IMPLICIT_CONVERSIONS=0)
# Every parsed JSON value knows the byte offset where it starts (start_pos()),
# which the provider parsers report as the line and column of an error.
target_compile_definitions(mov_io PRIVATE JSON_DIAGNOSTIC_POSITIONS=1)

# Wire formats (docs/providers-design.md section 4): request targets and the
# body checks in wire/, the JSON response parsers in json/ (the only sources
# that include nlohmann/json).
target_sources(
    mov_io
    PRIVATE
        wire/body.cpp
        wire/service.cpp
        wire/coops_targets.cpp
        json/decode.cpp
        json/document.cpp
        json/coops_classify.cpp
        json/coops_data.cpp
        json/coops_metadata.cpp
)

# USGS Water Data (docs/providers-design.md section 4.9): next links
# (Verbatim), targets and unit spellings in wire/, the page readers in json/.
target_sources(
    mov_io
    PRIVATE
        wire/verbatim.cpp
        wire/usgs_targets.cpp
        json/usgs_page.cpp
        json/usgs_classify.cpp
        json/usgs_items.cpp
        json/usgs_series.cpp
)

# NDBC (section 4.4, 4.5): the file targets, the standard-met text parser,
# the activestations.xml reader and its records; gunzip for the
# .txt.gz files (gzip.cpp, the only source that includes zlib).
target_sources(
    mov_io
    PRIVATE gzip.cpp wire/ndbc_targets.cpp wire/ndbc_stdmet.cpp wire/ndbc_xml.cpp wire/ndbc_stations.cpp
)

# XML answers: the pull scanner (NDBC's station list is its first user).
target_sources(mov_io PRIVATE wire/xml_scan.cpp)

# ADCIRC ASCII output and the HWM file.
target_sources(
    mov_io
    PRIVATE model_number.cpp table_error.cpp adcirc_station_file.cpp adcirc_ascii.cpp hwm_file.cpp
)
# IMEDS and CSV.
target_sources(
    mov_io
    PRIVATE csv_cell.cpp csv_export.cpp skill_csv.cpp imeds.cpp imeds_write.cpp normalize.cpp station_names.cpp
)

# Stations' series as one table for the export writers (assemble), shared by
# the CLI's fetch and the app's export.
target_sources(mov_io PRIVATE series_table.cpp)

# ADCIRC netCDF station output and D-Flow FM history files, and what the
# netCDF readers share (model_netcdf).
target_sources(
    mov_io
    PRIVATE adcirc_netcdf.cpp adcirc_run.cpp adcirc_schema.cpp dflow.cpp model_netcdf.cpp
)

# File-type detection.
target_sources(mov_io PRIVATE file_type.cpp netcdf_kind.cpp json/session_header.cpp)

# The station netCDF format: the entry points (dispatch), the daily file
# (daily: decision 34, SN 16), the v5 writer and
# reader (open, samples), the foreign CF and legacy v4 readers, and what the
# readers share.
target_sources(
    mov_io
    PRIVATE
        station_netcdf_daily.cpp
        station_netcdf_dispatch.cpp
        station_netcdf_write.cpp
        station_netcdf_open.cpp
        station_netcdf_samples.cpp
        station_netcdf_foreign_facts.cpp
        station_netcdf_foreign_open.cpp
        station_netcdf_foreign_read.cpp
        station_netcdf_foreign_schema.cpp
        station_netcdf_legacy.cpp
        station_netcdf_shared.cpp
)

# The station catalog (docs/station-catalog.md): the model and its load and
# refresh rules, the writer, the reader (json/: the SAX reader's schemas), the
# CO-OPS merge of the station lists; the series JSON (docs/series-json.md);
# the JSON text helpers they share.
target_sources(
    mov_io
    PRIVATE
        json_blocks.cpp
        json/gauge_block.cpp
        json/session_data.cpp
        json/session_decode.cpp
        json/session_layers.cpp
        json/session_read.cpp
        json/session_series.cpp
        json/session_values.cpp
        json/session_work.cpp
        session.cpp
        session_write.cpp
        json_write.cpp
        series_json.cpp
        station_catalog.cpp
        network/coops.cpp
        network/usgs.cpp
        network/ndbc.cpp
        station_catalog_write.cpp
        json/station_catalog_read.cpp
        wire/coops_catalog.cpp
)

# GeoJSON for the map's station sources (docs/gui-design.md section 5.2).
target_sources(mov_io PRIVATE geojson.cpp)

# GitHub's latest release (docs/providers-design.md section 6.8): the update
# check's target and body reader.
target_sources(mov_io PRIVATE json/github.cpp)

# The networks of plain gauges: each one's readers and its catalog.
mov_network_files(network_files network/@.cpp wire/@.cpp json/@.cpp)
if(network_files)
    target_sources(mov_io PRIVATE ${network_files})
endif()

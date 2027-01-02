# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 Zach Cobell

# mov_fetch: the Qt-free orchestration of provider fetches
# (docs/providers-design.md §5): errors and labels, the units of each
# provider's plan, merging, retry and origin policies, and the sans-IO
# machine. Pure functions over values, no clock, threads or bytes on the
# wire.
#
# Two words for the two halves of a provider: a plan (plan/*.hpp,
# *_plan.cpp) says which units a fetch has and which follow each one (the
# windows, the pages, NDBC's fallbacks); a spec (spec/*.hpp, spec_*.cpp)
# says how each unit is spelled on the wire, parsed and merged. The
# machine runs a spec; a spec asks its plan.

mov_add_module(
    fetch
    SOURCES coops_plan.cpp describe.cpp error.cpp estimate.cpp gate.cpp ndbc_plan.cpp retry_after.cpp usgs_plan.cpp
    PUBLIC_LINK mov::io
)

# The provider specs (docs/providers-design.md §6.11): each stage's
# targets, parse, successors and merge over io's wire formats, for the
# providers' jobs and the CLI. Qt-free, so they are tested with recorded
# bodies in virtual time.
target_sources(
    mov_fetch
    PRIVATE
        spec_catalog.cpp
        spec_coops.cpp
        spec_finish.cpp
        spec_gauge.cpp
        spec_github.cpp
        spec_ndbc.cpp
        spec_series.cpp
        spec_usgs.cpp
)

# The networks of plain gauges: each one's plans.
mov_network_files(network_files @_plan.cpp)
if(network_files)
    target_sources(mov_fetch PRIVATE ${network_files})
endif()

# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 Zach Cobell

# mov_fetch: the Qt-free orchestration of provider fetches
# (docs/providers-design.md §5): errors and labels, the units of each
# provider's plan, merging, retry and origin policies, and the sans-IO
# machine. Pure functions over values, no clock, threads or bytes on the
# wire.

mov_add_module(
    fetch
    SOURCES coops_plan.cpp error.cpp gate.cpp ndbc_plan.cpp retry_after.cpp usgs_plan.cpp
    PUBLIC_LINK mov::io
)

# The provider specs (docs/providers-design.md §6.11, P7): each stage's
# targets, parse, successors and merge over io's wire formats, for the
# providers' jobs and the CLI. Qt-free, so they are tested with recorded
# bodies in virtual time.
target_sources(
    mov_fetch
    PRIVATE spec_catalog.cpp spec_coops.cpp spec_finish.cpp spec_github.cpp spec_ndbc.cpp spec_usgs.cpp
)

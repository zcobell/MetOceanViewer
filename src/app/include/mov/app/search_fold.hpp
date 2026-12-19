// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QString>
#include <string>

#include "mov/core/station.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/view/search.hpp"

namespace mov::app {

/// `text` as station search compares it (docs/gui-design.md §4.8):
/// compatibility-decomposed (NFKD), its combining marks removed, then
/// case-folded, in UTF-8. So "Île" and "ile" fold alike, as do "Ⅻ" and
/// "xii".
[[nodiscard]] std::string fold_for_search(const QString& text);

/// `station`'s search entry, folded.
template <io::CatalogProvider P>
[[nodiscard]] view::SearchEntry search_entry_of(
    const core::GaugeStation<P>& station);

/// The search entries of `catalog`'s stations, folded. CPU work: built on
/// the pool with the layer (build_layer).
template <io::CatalogProvider P>
[[nodiscard]] view::SearchIndex search_index_of(const io::Catalog<P>& catalog);

}  // namespace mov::app

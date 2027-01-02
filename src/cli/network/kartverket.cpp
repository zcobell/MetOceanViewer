// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2027 Zach Cobell

#include "mov/core/provider/kartverket.hpp"

#include <expected>
#include <span>
#include <string>
#include <string_view>

#include "../selection_templates.hpp"
#include "../station_list_templates.hpp"
#include "mov/cli/network_command.hpp"
#include "mov/cli/selection.hpp"
#include "mov/cli/station_list.hpp"
#include "mov/cli/to_command.hpp"
#include "mov/core/provider/station_type.hpp"
#include "mov/io/error.hpp"
#include "mov/io/station_catalog.hpp"

namespace mov::cli {

// NOLINTNEXTLINE(misc-unused-using-decls): the instantiations name it.
using core::provider::Kartverket;

template std::expected<StationList<Kartverket>, StationsFileError>
    parse_stations_file<Kartverket>(std::string_view);
template std::expected<Selected<Kartverket>, UsageError>
select_stations<Kartverket>(const io::Catalog<Kartverket>&,
                            const ResolvedSelection<Kartverket>&,
                            const OfferCheck<Kartverket>&, core::TypeSet,
                            std::string_view, HelpTopic);
template std::string types_text<Kartverket>(core::TypeSet);
template std::expected<std::string, io::FormatError>
format_station_list<Kartverket>(const io::CatalogHeader&,
                                std::span<const io::CatalogEntry<Kartverket>>,
                                ListFormat);
template std::expected<std::string, io::FormatError>
format_station_show<Kartverket>(const io::CatalogHeader&,
                                const io::CatalogEntry<Kartverket>&,
                                ListFormat);

}  // namespace mov::cli

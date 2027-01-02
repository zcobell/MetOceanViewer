// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// What the writers of the station catalog (docs/station-catalog.md) and of the
// session (docs/session-format.md) share, above detail/json_write.hpp. Private
// to mov::io.

#pragma once

#include <expected>
#include <optional>
#include <string>
#include <string_view>

#include "mov/core/provider/gauge.hpp"
#include "mov/core/provider/station_type.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/station.hpp"
#include "mov/core/time.hpp"
#include "mov/core/units.hpp"
#include "mov/io/detail/json_write.hpp"
#include "mov/io/error.hpp"

namespace mov::io::detail {

/// Writes the members of one object: `,` between them.
class Members {
 public:
  explicit Members(std::string& out) : out_{out} { out_.push_back('{'); }
  Members(const Members&) = delete;
  Members& operator=(const Members&) = delete;
  Members(Members&&) = delete;
  Members& operator=(Members&&) = delete;
  ~Members() = default;

  /// Starts member `name`; the caller appends its value.
  std::string& member(std::string_view name) {
    if (not first_) {
      out_.push_back(',');
    }
    first_ = false;
    json_text::append_string(out_, name);
    out_.push_back(':');
    return out_;
  }

  void close() { out_.push_back('}'); }

 private:
  std::string& out_;
  bool first_ = true;
};

/// What a format cannot hold, found before anything is written.
using Checked = std::expected<void, FormatError>;

/// UTF-8 without NUL: what is read back as station text.
[[nodiscard]] bool is_station_text(std::string_view text);

/// Whether the unit's text reads back as the same unit: else
/// `noncanonical_unit` about `subject`.
[[nodiscard]] Checked check_unit(const core::Unit& unit,
                                 std::string_view subject);

/// Both days have four-digit years.
[[nodiscard]] Checked check_validity(const core::ValidRange& validity,
                                     std::string_view subject);
/// `first` and `last`, each if it is known.
void append_validity(Members& m, const core::ValidRange& validity);

/// Every series can be written: its texts, unit and days.
[[nodiscard]] Checked check_usgs_series(const core::usgs::SeriesSet& set,
                                        std::string_view subject);
/// The array of a site's series, in the catalog's order.
void append_usgs_series(std::string& out, const core::usgs::SeriesSet& set);

/// core::Capabilities of a plain gauge, of whichever network: a catalog has
/// one form for them all (docs/station-catalog.md section 6.4).
struct GaugeBlock {
  core::StationType type;
  std::optional<core::StationText> credit;
  core::gauge::OfferedSet series;
};

/// The texts, units, days and times can be written.
[[nodiscard]] Checked check_gauge_block(const GaugeBlock& block,
                                        std::string_view subject);
void append_gauge_block(std::string& out, const GaugeBlock& block);

/// The word of a role: "observed", "predicted".
[[nodiscard]] std::string_view to_word(core::gauge::Role role) noexcept;

}  // namespace mov::io::detail

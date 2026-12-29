// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "json_blocks.hpp"

#include <algorithm>
#include <expected>
#include <ranges>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

#include "mov/core/joined.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/time.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/core/units.hpp"
#include "mov/core/utf8.hpp"
#include "mov/io/detail/json_write.hpp"
#include "mov/io/detail/reporting.hpp"
#include "mov/io/error.hpp"

namespace mov::io::detail {

namespace jt = json_text;

namespace {

[[nodiscard]] std::unexpected<FormatError> refuse(FormatErrc code,
                                                  std::string_view subject) {
  return std::unexpected{format_error(code, std::string{subject})};
}

// A site's series as a file lists them: by parameter, statistic and
// sublocation (a logical series, decision 37), then by the day each epoch
// begins (unknown first), then by id.
std::vector<const core::usgs::SeriesInfo*> in_file_order(
    const core::usgs::SeriesSet& set) {
  std::vector<const core::usgs::SeriesInfo*> order = core::to_vector(
      set.items() | std::views::transform(
                        [](const core::usgs::SeriesInfo& s) { return &s; }));
  std::ranges::sort(order, [](const core::usgs::SeriesInfo* a,
                              const core::usgs::SeriesInfo* b) {
    const auto a_first = a->validity.first();
    const auto b_first = b->validity.first();
    return std::tie(a->parameter, a->statistic, a->sublocation, a_first,
                    a->id) <
           std::tie(b->parameter, b->statistic, b->sublocation, b_first, b->id);
  });
  return order;
}

}  // namespace

bool is_station_text(std::string_view text) {
  return core::is_valid_utf8(text) and
         text.find('\0') == std::string_view::npos;
}

Checked check_unit(const core::Unit& unit, std::string_view subject) {
  if (core::parse_unit(core::udunits(unit)) != unit) {
    return refuse(FormatErrc::noncanonical_unit, subject);
  }
  return {};
}

Checked check_validity(const core::ValidRange& validity,
                       std::string_view subject) {
  for (const auto day : {validity.first(), validity.last()}) {
    if (day and not jt::four_digit_year(*day)) {
      return refuse(FormatErrc::time_out_of_range, subject);
    }
  }
  return {};
}

void append_validity(Members& m, const core::ValidRange& validity) {
  if (const auto first = validity.first()) {
    jt::append_date(m.member("first"), *first);
  }
  if (const auto last = validity.last()) {
    jt::append_date(m.member("last"), *last);
  }
}

Checked check_usgs_series(const core::usgs::SeriesSet& set,
                          std::string_view subject) {
  for (const core::usgs::SeriesInfo& s : set.items()) {
    if (not is_station_text(s.parameter_name) or
        not is_station_text(s.description)) {
      return refuse(FormatErrc::bad_encoding, subject);
    }
    if (s.unit) {
      if (auto ok = check_unit(*s.unit, subject); not ok) {
        return ok;
      }
    }
    if (auto ok = check_validity(s.validity, subject); not ok) {
      return ok;
    }
  }
  return {};
}

void append_usgs_series(std::string& out, const core::usgs::SeriesSet& set) {
  out.push_back('[');
  core::append_joined(
      out, in_file_order(set), ",",
      [](std::string& o, const core::usgs::SeriesInfo* p) {
        const core::usgs::SeriesInfo& s = *p;
        Members row{o};
        jt::append_string(row.member("id"), s.id.view());
        jt::append_string(row.member("parameter"), s.parameter.view());
        jt::append_string(row.member("statistic"), s.statistic.view());
        if (s.sublocation) {
          jt::append_string(row.member("sublocation"), s.sublocation->view());
        }
        if (not s.parameter_name.empty()) {
          jt::append_string(row.member("parameter_name"), s.parameter_name);
        }
        if (not s.description.empty()) {
          jt::append_string(row.member("description"), s.description);
        }
        if (s.primary) {
          row.member("primary") += "true";
        }
        if (s.unit) {
          jt::append_string(row.member("unit"), core::udunits(*s.unit));
        }
        append_validity(row, s.validity);
        row.close();
      });
  out.push_back(']');
}

}  // namespace mov::io::detail

// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/io/file_type.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <expected>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "model_netcdf.hpp"
#include "mov/core/ascii.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/units.hpp"
#include "mov/io/adcirc_ascii.hpp"
#include "mov/io/detail/session_header.hpp"
#include "mov/io/detail/text.hpp"
#include "mov/io/error.hpp"
#include "mov/io/gzip.hpp"
#include "mov/io/hwm_file.hpp"
#include "mov/io/netcdf/file.hpp"
#include "mov/io/read_limits.hpp"
#include "mov/io/text_file.hpp"
#include "netcdf_kind.hpp"

namespace mov::io {

namespace {

/// Enough for the header of any text format and many rows of it.
constexpr std::size_t sniff_bytes = std::size_t{1} << 16U;
/// The lines looked at.
constexpr std::size_t sniff_lines = 64;
constexpr std::size_t hwm_sniff_rows = 16;

constexpr std::array<std::string_view, 3> classic_magic{
    std::string_view{"CDF\x01", 4}, std::string_view{"CDF\x02", 4},
    std::string_view{"CDF\x05", 4}};
constexpr std::string_view hdf5_magic{"\x89HDF\r\n\x1a\n", 8};
/// The HDF5 superblock is at byte 0, or after a user block, which is 512 * 2^k
/// bytes (HDF5 file format specification, "Superblock": offsets 0, 512, 1024,
/// 2048, ...).
constexpr std::size_t first_user_block = 512;

bool has_hdf5_signature(std::string_view bytes) {
  if (bytes.starts_with(hdf5_magic)) {
    return true;
  }
  for (std::size_t offset = first_user_block;
       offset + hdf5_magic.size() <= bytes.size(); offset *= 2) {
    if (bytes.substr(offset).starts_with(hdf5_magic)) {
      return true;
    }
  }
  return false;
}

bool is_netcdf_magic(std::string_view bytes) {
  return has_hdf5_signature(bytes) or
         std::ranges::any_of(classic_magic, [bytes](std::string_view magic) {
           return bytes.starts_with(magic);
         });
}

std::expected<FileDetection, Error> netcdf_detection(
    const std::filesystem::path& path, const ReadLimits& limits) {
  auto kind = detail::with_file(path, limits, [](const nc::File& file) {
    return detail::classify_netcdf(file);
  });
  if (not kind) {
    return std::unexpected{std::move(kind).error()};
  }
  using core::Overloaded;
  return std::visit(
      Overloaded{[](const detail::kind::StationV5&) {
                   return FileDetection{FileType::station_netcdf};
                 },
                 [](const detail::kind::ForeignCf&) {
                   return FileDetection{FileType::foreign_cf_netcdf};
                 },
                 [](const detail::kind::LegacyStation&) {
                   return FileDetection{FileType::legacy_station_netcdf};
                 },
                 [](const detail::kind::Adcirc&) {
                   return FileDetection{FileType::adcirc_netcdf};
                 },
                 [](const detail::kind::Dflow&) {
                   return FileDetection{FileType::dflow_netcdf};
                 },
                 [](const detail::kind::LegacySession&) {
                   return FileDetection{FileType::legacy_session};
                 },
                 [](detail::kind::OtherFormat& other) {
                   return FileDetection{
                       OtherFormatDetected{.name = std::move(other.name)}};
                 },
                 [](const detail::kind::Unrecognized&) {
                   return FileDetection{FileType::unsupported_netcdf};
                 }},
      *kind);
}

// ---- text -------------------------------------------------------------------

/// The complete lines of `prefix` (a cut last line of a long file is
/// dropped), without line ends and without a byte order mark.
std::vector<std::string_view> lines_of(std::string_view prefix,
                                       bool truncated) {
  if (prefix.starts_with("\xEF\xBB\xBF")) {
    prefix.remove_prefix(3);
  }
  if (truncated) {
    // The last line of a cut prefix is cut too: drop it (all of it, if the
    // prefix has no line end).
    const std::size_t last_end = prefix.rfind('\n');
    prefix = last_end == std::string_view::npos
                 ? std::string_view{}
                 : prefix.substr(0, last_end + 1);
  }
  std::vector<std::string_view> lines;
  while (not prefix.empty() and lines.size() < sniff_lines) {
    const std::size_t end = prefix.find('\n');
    std::string_view line = prefix.substr(0, end);
    prefix.remove_prefix(end == std::string_view::npos ? prefix.size()
                                                       : end + 1);
    if (line.ends_with('\r')) {
      line.remove_suffix(1);
    }
    lines.push_back(line);
  }
  return lines;
}

bool all_digits(std::string_view word) {
  return not word.empty() and std::ranges::all_of(word, core::ascii::is_digit);
}

bool is_number(std::string_view word) {
  return detail::parse_double(word).has_value();
}

bool mentions_imeds(std::string_view line) {
  constexpr std::string_view needle = "imeds";  // lower case
  return not std::ranges::search(line, needle, {}, core::ascii::to_lower)
                 .empty();
}

/// `<name> <lat> <lon>`: an IMEDS station line.
bool is_station_line(std::string_view line) {
  const auto words = detail::split_ws<3>(line);
  return words and is_number((*words)[1]) and is_number((*words)[2]);
}

/// `yyyy mm dd hh mi [ss] value`: an IMEDS row.
bool is_row(std::string_view line) {
  const std::vector<std::string_view> words = detail::split_ws(line);
  if (words.size() != 6 and words.size() != 7) {
    return false;
  }
  const std::size_t date_words = words.size() - 1;
  return std::ranges::all_of(
             words.begin(),
             words.begin() + static_cast<std::ptrdiff_t>(date_words),
             all_digits) and
         is_number(words.back());
}

std::size_t skip_blank(const std::vector<std::string_view>& lines,
                       std::size_t from) {
  if (from >= lines.size()) {
    return from;
  }
  const auto rest = std::span{lines}.subspan(from);
  const auto text = std::ranges::find_if_not(
      rest, [](std::string_view line) { return detail::is_blank(line); });
  return from + static_cast<std::size_t>(text - rest.begin());
}

/// The first `count` lines (all of them when there are fewer), each ended by
/// '\n'.
std::string head_text(std::span<const std::string_view> lines,
                      std::size_t count) {
  std::string head;
  for (const std::string_view line :
       lines.first(std::min(count, lines.size()))) {
    head.append(line);
    head.push_back('\n');
  }
  return head;
}

/// The IMEDS banner: a first line that is a comment (`%`) naming IMEDS, as
/// v4 wrote "% IMEDS generic format". A first line that merely mentions the
/// word (a description) is not one.
bool is_imeds_banner(std::string_view line) {
  const std::string_view text = core::ascii::trim(line);
  return text.starts_with('%') and mentions_imeds(text);
}

/// IMEDS: two free-text lines, a header, then blocks of a station line and its
/// rows (docs/legacy-formats.md 2.1). A file without the banner is still IMEDS
/// by the structure after the header.
bool looks_like_imeds(const std::vector<std::string_view>& lines) {
  if (not lines.empty() and is_imeds_banner(lines.front())) {
    return true;
  }
  const std::size_t station = skip_blank(lines, 3);
  if (station >= lines.size() or not is_station_line(lines[station])) {
    return false;
  }
  const std::size_t next = skip_blank(lines, station + 1);
  return next >= lines.size() or is_row(lines[next]) or
         is_station_line(lines[next]);
}

/// ADCIRC ASCII output: a description line, the `NSnaps NStations DT NSPOOL
/// NCOLS` line (its header is returned), and the first snapshot's `time step`
/// line.
std::optional<AdcircAsciiHeader> adcirc_ascii_header(
    const std::vector<std::string_view>& lines) {
  if (lines.size() < 3) {
    return std::nullopt;
  }
  const auto header = parse_adcirc_ascii_header(head_text(lines, 2));
  if (not header) {
    return std::nullopt;
  }
  const auto words = detail::split_ws<2>(lines[2]);
  if (not(words and is_number((*words)[0]) and all_digits((*words)[1]))) {
    return std::nullopt;
  }
  return *header;
}

/// A high-water-mark CSV: its first rows parse.
bool looks_like_hwm(const std::vector<std::string_view>& lines) {
  const auto parsed = parse_hwm_csv(head_text(lines, hwm_sniff_rows),
                                    core::LengthUnit::meter, ReadContext{});
  return parsed.has_value() and not parsed->value.empty();
}

/// A session of v5: its first line says so.
bool looks_like_session(const std::vector<std::string_view>& lines) {
  return not lines.empty() and detail::is_session_header(lines.front());
}

/// A gzip file of which `prefix` is the start: a session, as sessions are
/// saved. The text formats are not read packed.
FileDetection gzip_detection(std::string_view prefix) {
  const std::string text =
      gunzip_start(std::as_bytes(std::span{prefix}), sniff_bytes);
  // Taken as cut, whether it is or not: a session's first line is not its
  // last, so it has its line end.
  return looks_like_session(lines_of(text, true)) ? FileType::session
                                                  : FileType::unrecognized_text;
}

FileDetection text_detection(std::string_view prefix, bool truncated) {
  if (prefix.find('\0') != std::string_view::npos) {
    return FileType::unrecognized_text;  // binary
  }
  const std::vector<std::string_view> lines = lines_of(prefix, truncated);
  if (looks_like_session(lines)) {
    return FileType::session;
  }
  // ADCIRC first: its two-column rows look like IMEDS station lines.
  if (const auto header = adcirc_ascii_header(lines)) {
    return AdcircAsciiDetected{.header = *header};
  }
  if (looks_like_imeds(lines)) {
    return FileType::imeds;
  }
  if (looks_like_hwm(lines)) {
    return FileType::hwm_csv;
  }
  return FileType::unrecognized_text;
}

}  // namespace

std::string_view to_token(FileType type) noexcept {
  switch (type) {
    case FileType::station_netcdf:
      return "station_netcdf";
    case FileType::foreign_cf_netcdf:
      return "foreign_cf_netcdf";
    case FileType::legacy_station_netcdf:
      return "legacy_station_netcdf";
    case FileType::adcirc_netcdf:
      return "adcirc_netcdf";
    case FileType::dflow_netcdf:
      return "dflow_netcdf";
    case FileType::imeds:
      return "imeds";
    case FileType::adcirc_ascii:
      return "adcirc_ascii";
    case FileType::hwm_csv:
      return "hwm_csv";
    case FileType::session:
      return "session";
    case FileType::legacy_session:
      return "legacy_session";
    case FileType::unrecognized_text:
      return "unrecognized_text";
    case FileType::unsupported_netcdf:
      return "unsupported_netcdf";
    case FileType::other_format_netcdf:
      return "other_format_netcdf";
  }
  return "unrecognized_text";
}

std::expected<FileDetection, Error> detect_file(
    const std::filesystem::path& path, const ReadLimits& limits) {
  auto prefix = read_file_prefix(path, sniff_bytes);
  if (not prefix) {
    return std::unexpected{Error{std::move(prefix).error()}};
  }
  if (is_netcdf_magic(prefix->bytes)) {
    return netcdf_detection(path, limits);
  }
  if (has_gzip_magic(std::as_bytes(std::span{prefix->bytes}))) {
    return gzip_detection(prefix->bytes);
  }
  return text_detection(prefix->bytes, not prefix->whole_file);
}

}  // namespace mov::io

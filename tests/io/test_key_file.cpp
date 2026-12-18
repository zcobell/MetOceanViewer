// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The key file (docs/providers-design.md §8): the CLI's --api-key-file and
// the app's plain-text fallback (decision 35).

#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <optional>
#include <ostream>
#include <string>
#include <system_error>
#include <variant>
#include <vector>

#include "mov/io/detail/atomic_file.hpp"
#include "mov/io/error.hpp"
#include "mov/io/key_file.hpp"
#include "mov/test/scratch_dir.hpp"

#if !defined(_WIN32)
#include <sys/stat.h>
#endif

namespace {

namespace fs = std::filesystem;
using mov::io::FileError;
using mov::io::FileOp;
using mov::io::KeyFileErrc;
using mov::io::read_key_file;
using mov::io::write_key_file;
using mov::test::read_bytes;
using mov::test::ScratchDir;
using mov::test::write_bytes;

#if !defined(_WIN32)
// POSIX modes: Windows has none to check.
constexpr fs::perms owner_rw = fs::perms::owner_read | fs::perms::owner_write;

[[nodiscard]] fs::perms mode_of(const fs::path& path) {
  return fs::status(path).permissions() & fs::perms::mask;
}

// Sets the process's umask for its lifetime (the tests are single-threaded).
class ScopedUmask {
 public:
  explicit ScopedUmask(mode_t mask) : previous_{::umask(mask)} {}
  ScopedUmask(const ScopedUmask&) = delete;
  ScopedUmask& operator=(const ScopedUmask&) = delete;
  ScopedUmask(ScopedUmask&&) = delete;
  ScopedUmask& operator=(ScopedUmask&&) = delete;
  ~ScopedUmask() { ::umask(previous_); }

 private:
  mode_t previous_;
};
#endif

}  // namespace

TEST_CASE("read_key_file: a private regular file, trimmed", "[io][key_file]") {
  const ScratchDir dir;
  const auto path = dir / "key";
  write_bytes(path, "  abc123\n");
#if !defined(_WIN32)
  fs::permissions(path, owner_rw);
#endif
  CHECK(read_key_file(path) == std::string{"abc123"});
  const auto missing = read_key_file(dir / "none");
  REQUIRE_FALSE(missing);
  CHECK(missing.error().code == KeyFileErrc::cannot_read);
  CHECK(missing.error().error == std::errc::no_such_file_or_directory);
  CHECK(read_key_file(dir.path()).error().code == KeyFileErrc::not_regular);
  const auto big = dir / "big";
  write_bytes(big, std::string(5000, 'k'));
#if !defined(_WIN32)
  fs::permissions(big, fs::perms::owner_read);
#endif
  CHECK(read_key_file(big).error().code == KeyFileErrc::too_large);
#if !defined(_WIN32)
  fs::permissions(path, fs::perms::group_read, fs::perm_options::add);
  CHECK(read_key_file(path).error().code == KeyFileErrc::readable_by_others);
  fs::permissions(path, owner_rw | fs::perms::others_read);
  CHECK(read_key_file(path).error().code == KeyFileErrc::readable_by_others);
  // 0622: no one else may read it, but others may replace the key.
  fs::permissions(path,
                  owner_rw | fs::perms::group_write | fs::perms::others_write);
  CHECK(read_key_file(path).error().code == KeyFileErrc::writable_by_others);
  fs::permissions(path, owner_rw | fs::perms::group_write);
  CHECK(read_key_file(path).error().code == KeyFileErrc::writable_by_others);
#endif
}

TEST_CASE("write_key_file: the text and a newline, read back",
          "[io][key_file]") {
  const ScratchDir dir;
  const auto path = dir / "usgs-api-key";
  REQUIRE(write_key_file(path, "k3y-text"));
  CHECK(read_bytes(path) == "k3y-text\n");
  CHECK(read_key_file(path) == std::string{"k3y-text"});
  // A second write replaces the first; no temporary file is left.
  REQUIRE(write_key_file(path, "other"));
  CHECK(read_key_file(path) == std::string{"other"});
  CHECK(mov::test::entry_names(dir.path()) ==
        std::vector<std::string>{"usgs-api-key"});
}

#if !defined(_WIN32)
TEST_CASE("write_key_file: owner-only, whatever the umask or the old mode",
          "[io][key_file]") {
  const ScratchDir dir;
  const auto path = dir / "key";
  {
    const ScopedUmask open_umask{0};
    REQUIRE(write_key_file(path, "a"));
  }
  CHECK(mode_of(path) == owner_rw);
  {
    // A umask that clears the owner's write bit: still exactly 0600.
    const ScopedUmask strict_umask{0277};
    REQUIRE(write_key_file(path, "a2"));
  }
  CHECK(mode_of(path) == owner_rw);
  CHECK(read_key_file(path) == std::string{"a2"});

  // A file others could read is replaced by an owner-only one (the mode of
  // the old file is not copied, as write_text_atomic would).
  fs::permissions(path,
                  owner_rw | fs::perms::group_read | fs::perms::others_read);
  REQUIRE(write_key_file(path, "b"));
  CHECK(mode_of(path) == owner_rw);
  CHECK(read_key_file(path) == std::string{"b"});
}

TEST_CASE("write_private_text_atomic: the text is never readable by others",
          "[io][key_file]") {
  // The temporary file, inspected while the body writes, is already 0600:
  // there is no moment at which another user could open it.
  const ScratchDir dir;
  const auto path = dir / "key";
  constexpr std::uint64_t suffix = 0x5eedULL;
  const auto temp = mov::io::detail::temp_path_for(path, suffix);
  const ScopedUmask open_umask{0};
  fs::perms seen = fs::perms::unknown;
  const auto written = mov::io::detail::write_private_text_atomic(
      path,
      [&](std::ostream& out) -> mov::io::detail::TextBodyResult {
        seen = mode_of(temp);
        out << "secret";
        return {};
      },
      mov::io::detail::FaultInjector{.temp_suffix = suffix});
  REQUIRE(written);
  CHECK(seen == owner_rw);
  CHECK(mode_of(path) == owner_rw);
}
#endif

TEST_CASE("write_key_file: the refusals and failures", "[io][key_file]") {
  const ScratchDir dir;
  SECTION("a text read_key_file could not read back") {
    const auto path = dir / "key";
    const std::string text(mov::io::max_key_file_bytes, 'k');
    const auto written = write_key_file(path, text);
    REQUIRE_FALSE(written);
    CHECK(written.error() ==
          FileError{.op = FileOp::write,
                    .path = path,
                    .ec = std::make_error_code(std::errc::file_too_large)});
    CHECK_FALSE(fs::exists(path));
    // One byte fewer fits with its newline.
    CHECK(write_key_file(path, text.substr(1)));
  }
  SECTION("a directory that does not exist") {
    const auto written = write_key_file(dir / "absent" / "key", "k");
    REQUIRE_FALSE(written);
    CHECK(written.error().op == FileOp::create);
  }
#if !defined(_WIN32)
  SECTION("a read-only key file is not replaced") {
    const auto path = dir / "key";
    REQUIRE(write_key_file(path, "old"));
    fs::permissions(path, fs::perms::owner_read);
    const auto written = write_key_file(path, "new");
    REQUIRE_FALSE(written);
    CHECK(written.error().ec == std::errc::permission_denied);
    CHECK(read_key_file(path) == std::string{"old"});
  }
#endif
  SECTION("a failed directory fsync after the rename: written, not durable") {
    const auto path = dir / "key";
    const auto written = mov::io::detail::write_key_file(
        path, "new",
        mov::io::detail::FaultInjector{
            .fail_at = mov::io::detail::AtomicStage::fsync_dir});
    REQUIRE(written);
    CHECK(written->not_durable.transform([](const mov::io::FileError& e) {
      return e.op;
    }) == std::optional{FileOp::fsync_dir});
    CHECK(read_key_file(path) == std::string{"new"});
    CHECK(mov::test::entry_names(dir.path()) ==
          std::vector<std::string>{"key"});
  }
  SECTION("a failed rename leaves the old file and no temporary file") {
    const auto path = dir / "key";
    REQUIRE(write_key_file(path, "old"));
    const auto written = mov::io::detail::write_private_text_atomic(
        path,
        [](std::ostream& out) -> mov::io::detail::TextBodyResult {
          out << "new\n";
          return {};
        },
        mov::io::detail::FaultInjector{
            .fail_at = mov::io::detail::AtomicStage::rename});
    REQUIRE_FALSE(written);
    CHECK(std::get<FileError>(written.error()).op == FileOp::rename);
    CHECK(read_key_file(path) == std::string{"old"});
    CHECK(mov::test::entry_names(dir.path()) ==
          std::vector<std::string>{"key"});
  }
}

TEST_CASE("write_key_file: sweeps the temporary files a crash left",
          "[io][key_file]") {
  const ScratchDir dir;
  const auto old_temp = dir / ".mov-0123456789abcdef.tmp";
  const auto young_temp = dir / ".mov-fedcba9876543210.tmp";
  const auto other = dir / ".mov-not-ours.tmp";
  for (const auto& p : {old_temp, young_temp, other}) {
    write_bytes(p, "leftover-secret\n");
  }
  const auto long_ago =
      fs::file_time_type::clock::now() - std::chrono::minutes{2};
  fs::last_write_time(old_temp, long_ago);
  fs::last_write_time(other, long_ago);
  REQUIRE(write_key_file(dir / "key", "k3y"));
  // The stale one goes; one that may be another process's write in
  // progress stays, and so does a name that is not an atomic write's.
  CHECK(mov::test::entry_names(dir.path()) ==
        std::vector<std::string>{".mov-fedcba9876543210.tmp",
                                 ".mov-not-ours.tmp", "key"});
}

// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <fstream>
#include <functional>
#include <ios>
#include <optional>
#include <ostream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/stop_token.hpp"
#include "mov/io/detail/atomic_file.hpp"
#include "mov/io/error.hpp"
#include "mov/io/text_file.hpp"
#include "mov/test/scratch_dir.hpp"

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace {

using namespace std::string_literals;
using mov::io::Error;
using mov::io::FileError;
using mov::io::FileOp;
using mov::io::FormatErrc;
using mov::io::FormatError;
using mov::io::detail::AtomicStage;
using mov::io::detail::FaultInjector;
using mov::io::detail::TextBodyResult;
using mov::test::entry_names;
using mov::test::read_bytes;
using mov::test::ScratchDir;
using mov::test::write_bytes;

const std::error_code io_error = std::make_error_code(std::errc::io_error);

// A body that writes `text` and succeeds.
auto writing(std::string_view text) {
  return [text](std::ostream& out) -> TextBodyResult {
    out << text;
    return {};
  };
}

// The FileError inside an io::Error, or one with op `remove` and no path when
// it holds something else (so a wrong alternative fails the comparison).
FileError file_error_of(const Error& error) {
  const auto* file = std::get_if<FileError>(&error);
  return file != nullptr
             ? *file
             : FileError{.op = FileOp::remove, .path = {}, .ec = {}};
}

bool can_open_for_write(const std::filesystem::path& path) {
  std::ofstream out{path, std::ios::app | std::ios::binary};
  return out.is_open();
}

// Changes the working directory for its lifetime.
class ScopedCurrentDirectory {
 public:
  explicit ScopedCurrentDirectory(const std::filesystem::path& dir)
      : previous_{std::filesystem::current_path()} {
    std::filesystem::current_path(dir);
  }
  ScopedCurrentDirectory(const ScopedCurrentDirectory&) = delete;
  ScopedCurrentDirectory& operator=(const ScopedCurrentDirectory&) = delete;
  ScopedCurrentDirectory(ScopedCurrentDirectory&&) = delete;
  ScopedCurrentDirectory& operator=(ScopedCurrentDirectory&&) = delete;
  ~ScopedCurrentDirectory() {
    std::error_code ignored;
    std::filesystem::current_path(previous_, ignored);
  }

 private:
  std::filesystem::path previous_;
};

// Whether write_file_atomic accepts a body of type B.
template <class B>
concept AcceptedBody = mov::io::AtomicTextBody<B>;

}  // namespace

TEST_CASE("write_file_atomic creates a file", "[io][atomic]") {
  const ScratchDir dir;
  const auto target = dir / "out.txt";
  const auto result = mov::io::write_file_atomic(target, writing("hello\n"));
  REQUIRE(result.has_value());
  CHECK(read_bytes(target) == "hello\n");
  CHECK(entry_names(dir.path()) == std::vector<std::string>{"out.txt"});
}

TEST_CASE("write_file_atomic replaces an existing file", "[io][atomic]") {
  const ScratchDir dir;
  const auto target = dir / "out.txt";
  write_bytes(target, "old content that is longer than the new one");
  REQUIRE(mov::io::write_file_atomic(target, writing("new")).has_value());
  CHECK(read_bytes(target) == "new");
  CHECK(entry_names(dir.path()) == std::vector<std::string>{"out.txt"});
}

TEST_CASE("write_file_atomic writes bytes, not translated text",
          "[io][atomic]") {
  const ScratchDir dir;
  const auto target = dir / "out.bin";
  const std::string bytes = "a\r\nb\0c\n\xEF\xBB\xBF"s;
  REQUIRE(mov::io::write_file_atomic(
              target,
              [&bytes](std::ostream& out) -> TextBodyResult {
                out.write(bytes.data(),
                          static_cast<std::streamsize>(bytes.size()));
                return {};
              })
              .has_value());
  CHECK(read_bytes(target) == bytes);
}

TEST_CASE("write_file_atomic writes a large body", "[io][atomic]") {
  const ScratchDir dir;
  const auto target = dir / "big.txt";
  const std::string chunk(1000, 'x');
  REQUIRE(
      mov::io::write_file_atomic(target,
                                 [&chunk](std::ostream& out) -> TextBodyResult {
                                   for (int i = 0; i < 2000; ++i) {
                                     out << chunk;
                                   }
                                   return {};
                                 })
          .has_value());
  CHECK(read_bytes(target).size() == 2'000'000);
}

TEST_CASE("write_file_atomic can write an empty file", "[io][atomic]") {
  const ScratchDir dir;
  const auto target = dir / "empty.txt";
  write_bytes(target, "something");
  REQUIRE(
      mov::io::write_file_atomic(target, [](std::ostream&) -> TextBodyResult {
        return {};
      }).has_value());
  CHECK(read_bytes(target).empty());
  CHECK(std::filesystem::exists(target));
}

TEST_CASE("write_file_atomic accepts any callable with a stream",
          "[io][atomic]") {
  struct Writer {
    std::expected<void, FileError> operator()(std::ostream& out) const {
      out << "functor";
      return {};
    }
  };
  const ScratchDir dir;
  const auto target = dir / "out.txt";
  const Writer writer;
  REQUIRE(mov::io::write_file_atomic(target, writer).has_value());
  CHECK(read_bytes(target) == "functor");
  REQUIRE(mov::io::write_file_atomic(target, Writer{}).has_value());
  REQUIRE(
      mov::io::write_file_atomic(
          target, std::function<TextBodyResult(std::ostream&)>{writing("fn")})
          .has_value());
  CHECK(read_bytes(target) == "fn");
}

TEST_CASE("write_file_atomic works for a bare file name", "[io][atomic]") {
  const ScratchDir dir;
  const ScopedCurrentDirectory cd{dir.path()};
  REQUIRE(mov::io::write_file_atomic("bare.txt", writing("x")).has_value());
  CHECK(read_bytes(dir / "bare.txt") == "x");
  CHECK(entry_names(dir.path()) == std::vector<std::string>{"bare.txt"});
}

TEST_CASE("a long target name does not make the temporary name too long",
          "[io][atomic]") {
  const ScratchDir dir;
  const auto target = dir / (std::string(240, 'n') + ".txt");
  REQUIRE(mov::io::write_file_atomic(target, writing("x")).has_value());
  CHECK(read_bytes(target) == "x");
}

// A body must be able to say that it failed.
TEST_CASE(
    "a failing body leaves the target byte-identical and its error is returned",
    "[io][atomic][regression][B1]") {
  const ScratchDir dir;
  const auto target = dir / "out.txt";
  write_bytes(target, "precious\r\n\0bytes"s);
  const std::string before = read_bytes(target);

  const FormatError format{.code = FormatErrc::time_missing, .subject = "time"};
  const auto format_failure = mov::io::write_file_atomic(
      target, [&format](std::ostream& out) -> std::expected<void, FormatError> {
        out << "partial";
        return std::unexpected{format};
      });
  REQUIRE(not format_failure.has_value());
  CHECK(format_failure.error() == Error{format});
  CHECK(read_bytes(target) == before);
  CHECK(entry_names(dir.path()) == std::vector<std::string>{"out.txt"});

  const FileError file{.op = FileOp::read, .path = "elsewhere", .ec = io_error};
  const auto io_failure = mov::io::write_file_atomic(
      target, [&file](std::ostream&) -> std::expected<void, Error> {
        return std::unexpected{Error{file}};
      });
  REQUIRE(not io_failure.has_value());
  CHECK(io_failure.error() == Error{file});
  CHECK(read_bytes(target) == before);

  // The same body creates nothing when there was no target.
  const auto absent = dir / "absent.txt";
  CHECK(not mov::io::write_file_atomic(
                absent,
                [&format](std::ostream&) -> std::expected<void, FormatError> {
                  return std::unexpected{format};
                })
                .has_value());
  CHECK(not std::filesystem::exists(absent));
  CHECK(entry_names(dir.path()) == std::vector<std::string>{"out.txt"});
}

TEST_CASE("only a body that can report an error is accepted",
          "[io][atomic][regression][B1]") {
  using Ostream = std::ostream&;
  auto returns_void = [](Ostream) {};
  auto returns_bool = [](Ostream) { return true; };
  auto returns_int = [](Ostream) { return 0; };
  auto returns_expected_int = [](Ostream) -> std::expected<void, int> {
    return {};
  };
  auto returns_expected_value = [](Ostream) -> std::expected<int, FileError> {
    return 0;
  };
  auto returns_file = [](Ostream) -> std::expected<void, FileError> {
    return {};
  };
  auto returns_format = [](Ostream) -> std::expected<void, FormatError> {
    return {};
  };
  auto returns_error = [](Ostream) -> std::expected<void, Error> { return {}; };
  auto takes_nothing = [] {};

  STATIC_REQUIRE_FALSE(AcceptedBody<decltype(returns_void)>);
  STATIC_REQUIRE_FALSE(AcceptedBody<decltype(returns_bool)>);
  STATIC_REQUIRE_FALSE(AcceptedBody<decltype(returns_int)>);
  STATIC_REQUIRE_FALSE(AcceptedBody<decltype(returns_expected_int)>);
  STATIC_REQUIRE_FALSE(AcceptedBody<decltype(returns_expected_value)>);
  STATIC_REQUIRE_FALSE(AcceptedBody<decltype(takes_nothing)>);
  STATIC_REQUIRE(AcceptedBody<decltype(returns_file)>);
  STATIC_REQUIRE(AcceptedBody<decltype(returns_format)>);
  STATIC_REQUIRE(AcceptedBody<decltype(returns_error)>);
  STATIC_REQUIRE(AcceptedBody<decltype(returns_file)&>);
}

TEST_CASE("a stream that fails during the body fails the write",
          "[io][atomic]") {
  const ScratchDir dir;
  const auto target = dir / "out.txt";
  write_bytes(target, "precious");
  const auto result = mov::io::write_file_atomic(
      target, [](std::ostream& out) -> TextBodyResult {
        out << "partial";
        out.setstate(std::ios::failbit);
        return {};
      });
  REQUIRE(not result.has_value());
  const FileError error = file_error_of(result.error());
  CHECK(error.op == FileOp::write);
  CHECK(error.path == target);
  // Never a zero error code, even when the C library recorded no cause.
  CHECK(static_cast<bool>(error.ec));
  CHECK(read_bytes(target) == "precious");
  CHECK(entry_names(dir.path()) == std::vector<std::string>{"out.txt"});
}

TEST_CASE("a body that throws leaves the target and the directory untouched",
          "[io][atomic]") {
  const ScratchDir dir;
  const auto target = dir / "out.txt";
  write_bytes(target, "precious");
  const auto throwing = [](std::ostream& out) -> TextBodyResult {
    out << "partial";
    throw std::runtime_error{"body failed"};
  };
  CHECK_THROWS_AS(
      static_cast<void>(mov::io::write_file_atomic(target, throwing)),
      std::runtime_error);
  CHECK(read_bytes(target) == "precious");
  CHECK(entry_names(dir.path()) == std::vector<std::string>{"out.txt"});
}

// Every stage can fail. Before the rename the target is byte-identical to what
// it was (v4 deleted it first, so a failed save lost it) and the directory
// holds no temporary file; a failure of the directory fsync comes after the
// rename, so the target is the complete new file, but the error is still
// reported.
TEST_CASE("fault injection at every stage", "[io][atomic][regression][B19]") {
  struct Case {
    AtomicStage stage;
    FileOp op;
    bool replaced;  // the target holds the new content afterwards
  };
  const std::array cases{
      Case{.stage = AtomicStage::create,
           .op = FileOp::create,
           .replaced = false},
      Case{.stage = AtomicStage::body, .op = FileOp::write, .replaced = false},
      Case{.stage = AtomicStage::close, .op = FileOp::close, .replaced = false},
      Case{.stage = AtomicStage::fsync_file,
           .op = FileOp::fsync,
           .replaced = false},
      Case{.stage = AtomicStage::rename,
           .op = FileOp::rename,
           .replaced = false},
      Case{.stage = AtomicStage::fsync_dir,
           .op = FileOp::fsync_dir,
           .replaced = true},
  };
  for (const Case& c : cases) {
    DYNAMIC_SECTION("stage " << static_cast<int>(c.stage)) {
      const ScratchDir dir;
      const auto target = dir / "out.txt";
      write_bytes(target, "old");
      const auto result = mov::io::detail::write_text_atomic(
          target, writing("new"), FaultInjector{.fail_at = c.stage});
      REQUIRE(not result.has_value());
      CHECK(result.error() ==
            Error{FileError{.op = c.op, .path = target, .ec = io_error}});
      CHECK(read_bytes(target) == (c.replaced ? "new" : "old"));
      CHECK(entry_names(dir.path()) == std::vector<std::string>{"out.txt"});
    }
  }
}

TEST_CASE("an injected fault carries the code it was given", "[io][atomic]") {
  const ScratchDir dir;
  const auto target = dir / "out.txt";
  const auto no_space = std::make_error_code(std::errc::no_space_on_device);
  // A full disk shows at any of these.
  for (const AtomicStage stage :
       {AtomicStage::body, AtomicStage::close, AtomicStage::fsync_file}) {
    const auto result = mov::io::detail::write_text_atomic(
        target, writing("x"),
        FaultInjector{.fail_at = stage, .code = no_space});
    REQUIRE(not result.has_value());
    CHECK(file_error_of(result.error()).ec == std::errc::no_space_on_device);
    CHECK(entry_names(dir.path()).empty());
  }
}

// A file system that has no directory fsync (EINVAL, ENOTSUP, EOPNOTSUPP) has
// nothing more to give; that is not a failed write.
TEST_CASE("an unsupported directory fsync is not an error", "[io][atomic]") {
  for (const std::errc unsupported :
       {std::errc::invalid_argument, std::errc::not_supported,
        std::errc::operation_not_supported}) {
    const ScratchDir dir;
    const auto target = dir / "out.txt";
    const auto result = mov::io::detail::write_text_atomic(
        target, writing("new"),
        FaultInjector{.fail_at = AtomicStage::fsync_dir,
                      .code = std::make_error_code(unsupported)});
    CHECK(result.has_value());
    CHECK(read_bytes(target) == "new");
    CHECK(entry_names(dir.path()) == std::vector<std::string>{"out.txt"});
  }
  // Any other failure of that stage is reported.
  const ScratchDir dir;
  const auto target = dir / "out.txt";
  const auto failed = mov::io::detail::write_text_atomic(
      target, writing("new"),
      FaultInjector{.fail_at = AtomicStage::fsync_dir,
                    .code = std::make_error_code(std::errc::io_error)});
  REQUIRE(not failed.has_value());
  CHECK(file_error_of(failed.error()).op == FileOp::fsync_dir);
}

// The same code at another stage is an error: only the directory fsync has
// this exemption.
TEST_CASE("EINVAL at the file fsync is an error", "[io][atomic]") {
  const ScratchDir dir;
  const auto target = dir / "out.txt";
  const auto result = mov::io::detail::write_text_atomic(
      target, writing("new"),
      FaultInjector{.fail_at = AtomicStage::fsync_file,
                    .code = std::make_error_code(std::errc::invalid_argument)});
  REQUIRE(not result.has_value());
  CHECK(file_error_of(result.error()).op == FileOp::fsync);
}

TEST_CASE("a failed write does not create a target that was absent",
          "[io][atomic][regression][B19]") {
  for (const AtomicStage stage :
       {AtomicStage::create, AtomicStage::body, AtomicStage::close,
        AtomicStage::fsync_file, AtomicStage::rename}) {
    const ScratchDir dir;
    const auto target = dir / "absent.txt";
    const auto result = mov::io::detail::write_text_atomic(
        target, writing("new"), FaultInjector{.fail_at = stage});
    REQUIRE(not result.has_value());
    CHECK(not std::filesystem::exists(target));
    CHECK(entry_names(dir.path()).empty());
  }
}

TEST_CASE("the injector with no stage lets the write succeed", "[io][atomic]") {
  const ScratchDir dir;
  const auto target = dir / "out.txt";
  REQUIRE(
      mov::io::detail::write_text_atomic(target, writing("ok"), FaultInjector{})
          .has_value());
  CHECK(read_bytes(target) == "ok");
}

TEST_CASE("the temporary file is created exclusively",
          "[io][atomic][regression][B19]") {
  const ScratchDir dir;
  const auto target = dir / "out.txt";
  write_bytes(target, "old");
  const FaultInjector fault{.temp_suffix = 0xABCDEF};
  const auto temp = mov::io::detail::temp_path_for(target, fault.temp_suffix);
  write_bytes(temp, "someone else's file");

  const auto result =
      mov::io::detail::write_text_atomic(target, writing("new"), fault);
  REQUIRE(not result.has_value());
  const FileError error = file_error_of(result.error());
  CHECK(error.op == FileOp::create);
  CHECK(error.path == target);
  CHECK(error.ec == std::errc::file_exists);
  // Neither the target nor the file that was in the way was touched or
  // removed.
  CHECK(read_bytes(target) == "old");
  CHECK(read_bytes(temp) == "someone else's file");
}

TEST_CASE("temporary file names are unique, hidden and next to the target",
          "[io][atomic]") {
  const std::filesystem::path target =
      std::filesystem::path{"some"} / "dir" / "out.txt";
  const auto first = mov::io::detail::temp_path_for(target, std::nullopt);
  const auto second = mov::io::detail::temp_path_for(target, std::nullopt);
  CHECK(first != second);
  for (const auto& temp : {first, second}) {
    CHECK(temp.parent_path() == target.parent_path());
    const std::string name = temp.filename().string();
    CHECK(name.starts_with(".mov-"));
    CHECK(name.ends_with(".tmp"));
    // ".mov-" + 16 hex digits + ".tmp", whatever the target is called.
    CHECK(name.size() == 5 + 16 + 4);
  }
  CHECK(mov::io::detail::temp_path_for(target, 0x1F) ==
        std::filesystem::path{"some"} / "dir" / ".mov-000000000000001f.tmp");
  CHECK(mov::io::detail::temp_path_for("bare.txt", 0x1F) ==
        std::filesystem::path{".mov-000000000000001f.tmp"});
}

TEST_CASE("a target that is a directory is refused before anything is written",
          "[io][atomic]") {
  const ScratchDir dir;
  const auto target = dir / "occupied";
  std::filesystem::create_directory(target);
  write_bytes(target / "inside.txt", "keep");

  bool asked = false;
  const auto result = mov::io::write_file_atomic(
      target, [&asked](std::ostream&) -> TextBodyResult {
        asked = true;
        return {};
      });
  REQUIRE(not result.has_value());
  CHECK_FALSE(asked);
  CHECK(file_error_of(result.error()) ==
        FileError{.op = FileOp::open,
                  .path = target,
                  .ec = std::make_error_code(std::errc::is_a_directory)});
  CHECK(std::filesystem::is_directory(target));
  CHECK(read_bytes(target / "inside.txt") == "keep");
  CHECK(entry_names(dir.path()) == std::vector<std::string>{"occupied"});
}

// ---- symbolic links ---------------------------------------------------------

namespace {

/// Skips where the user may not make links (Windows without developer mode).
void link_to(const std::filesystem::path& to,
             const std::filesystem::path& link) {
  std::error_code ec;
  std::filesystem::create_symlink(to, link, ec);
  if (ec) {
    SKIP("cannot create a symbolic link here: " << ec.message());
  }
  if (not std::filesystem::is_symlink(link)) {
    SKIP("no symbolic link was made, without an error (Wine)");
  }
}

}  // namespace

TEST_CASE("a symbolic link stays, and what it names is written",
          "[io][atomic]") {
  const ScratchDir dir;
  const auto real_dir = dir / "real";
  std::filesystem::create_directory(real_dir);
  const auto link = dir / "link.txt";
  // Named from the link's folder; the target may not be there yet.
  link_to(std::filesystem::path{"real"} / "out.txt", link);
  for (const std::string_view text : {"created", "replaced"}) {
    CAPTURE(text);
    REQUIRE(mov::io::write_file_atomic(link, writing(text)).has_value());
    CHECK(std::filesystem::is_symlink(link));
    CHECK_FALSE(std::filesystem::is_symlink(real_dir / "out.txt"));
    CHECK(read_bytes(real_dir / "out.txt") == text);
  }
  // Through a second link, and an absolute one.
  link_to(link, dir / "second.txt");
  REQUIRE(mov::io::write_file_atomic(dir / "second.txt", writing("again"))
              .has_value());
  CHECK(read_bytes(real_dir / "out.txt") == "again");
  CHECK(entry_names(real_dir) == std::vector<std::string>{"out.txt"});
  CHECK(entry_names(dir.path()) ==
        std::vector<std::string>{"link.txt", "real", "second.txt"});
}

TEST_CASE("an error behind a symbolic link names the link", "[io][atomic]") {
  const ScratchDir dir;
  const auto link = dir / "link.txt";
  link_to("real.txt", link);
  write_bytes(dir / "real.txt", "old");
  const auto failed = mov::io::detail::write_text_atomic(
      link, writing("new"), FaultInjector{.fail_at = AtomicStage::rename});
  REQUIRE(not failed.has_value());
  CHECK(file_error_of(failed.error()) ==
        FileError{.op = FileOp::rename, .path = link, .ec = io_error});
  CHECK(read_bytes(dir / "real.txt") == "old");
  CHECK(entry_names(dir.path()) ==
        std::vector<std::string>{"link.txt", "real.txt"});
}

TEST_CASE("links that go round, or lead to a directory, are refused",
          "[io][atomic]") {
  const ScratchDir dir;
  link_to("b", dir / "a");
  link_to("a", dir / "b");
  const auto round = mov::io::write_file_atomic(dir / "a", writing("x"));
  REQUIRE(not round.has_value());
  CHECK(file_error_of(round.error()) ==
        FileError{.op = FileOp::open,
                  .path = dir / "a",
                  .ec = std::make_error_code(
                      std::errc::too_many_symbolic_link_levels)});
  std::filesystem::create_directory(dir / "folder");
  link_to("folder", dir / "to_folder");
  const auto folder =
      mov::io::write_file_atomic(dir / "to_folder", writing("x"));
  REQUIRE(not folder.has_value());
  CHECK(file_error_of(folder.error()).ec == std::errc::is_a_directory);
  CHECK(entry_names(dir / "folder").empty());
}

TEST_CASE("a missing directory fails the create", "[io][atomic]") {
  const ScratchDir dir;
  const auto target = dir / "no_such_dir" / "out.txt";
  const auto result = mov::io::write_file_atomic(target, writing("x"));
  REQUIRE(not result.has_value());
  const FileError error = file_error_of(result.error());
  CHECK(error.op == FileOp::create);
  CHECK(error.path == target);
  CHECK(error.ec == std::errc::no_such_file_or_directory);
  CHECK(entry_names(dir.path()).empty());
}

TEST_CASE("a directory that cannot be written fails the create",
          "[io][atomic][posix]") {
  const ScratchDir dir;
  const auto locked = dir / "locked";
  std::filesystem::create_directory(locked);
  std::filesystem::permissions(
      locked,
      std::filesystem::perms::owner_read | std::filesystem::perms::owner_exec,
      std::filesystem::perm_options::replace);
  if (can_open_for_write(locked / "probe")) {
    SKIP("this process can write to read-only directories (running as root?)");
  }
  const auto result =
      mov::io::write_file_atomic(locked / "out.txt", writing("x"));
  REQUIRE(not result.has_value());
  const FileError error = file_error_of(result.error());
  CHECK(error.op == FileOp::create);
  CHECK(error.ec == std::errc::permission_denied);
}

TEST_CASE("a read-only target is not silently replaced",
          "[io][atomic][posix]") {
  const ScratchDir dir;
  const auto target = dir / "readonly.txt";
  write_bytes(target, "protected");
  std::filesystem::permissions(target,
                               std::filesystem::perms::owner_read |
                                   std::filesystem::perms::group_read |
                                   std::filesystem::perms::others_read,
                               std::filesystem::perm_options::replace);
  const auto result = mov::io::write_file_atomic(target, writing("new"));
  REQUIRE(not result.has_value());
  const FileError error = file_error_of(result.error());
  CHECK(error.op == FileOp::open);
  CHECK(error.path == target);
  CHECK(error.ec == std::errc::permission_denied);
  CHECK(read_bytes(target) == "protected");
  CHECK(entry_names(dir.path()) == std::vector<std::string>{"readonly.txt"});
}

TEST_CASE("the new file keeps the permission bits of the one it replaces",
          "[io][atomic][posix]") {
  namespace fs = std::filesystem;
#if defined(_WIN32)
  // Windows has only a read-only attribute: status() reports 0777 or 0555.
  SKIP("Windows has no group or other permission bits");
#endif
  const ScratchDir dir;
  const auto target = dir / "shared.txt";
  write_bytes(target, "old");
  const fs::perms wanted = fs::perms::owner_read | fs::perms::owner_write |
                           fs::perms::group_read | fs::perms::group_write;
  fs::permissions(target, wanted, fs::perm_options::replace);

  REQUIRE(mov::io::write_file_atomic(target, writing("new")).has_value());
  CHECK(read_bytes(target) == "new");
  CHECK((fs::status(target).permissions() &
         (fs::perms::owner_all | fs::perms::group_all |
          fs::perms::others_all)) == wanted);
}

#if !defined(_WIN32)

namespace {

using std::filesystem::perms;
constexpr perms private_mode = perms::owner_read | perms::owner_write;

/// A target of `mode` with the content "old".
void make_target(const std::filesystem::path& target, perms mode) {
  write_bytes(target, "old");
  std::filesystem::permissions(target, mode,
                               std::filesystem::perm_options::replace);
}

[[nodiscard]] perms mode_of(const std::filesystem::path& path) {
  return std::filesystem::status(path).permissions() & perms::mask;
}

}  // namespace

TEST_CASE("a file system without modes has none to keep",
          "[io][atomic][posix]") {
  for (const std::errc unsupported :
       {std::errc::not_supported, std::errc::operation_not_supported}) {
    const ScratchDir dir;
    const auto target = dir / "out.txt";
    make_target(target, private_mode);
    CHECK(mov::io::detail::write_text_atomic(
              target, writing("new"),
              FaultInjector{.fail_at = AtomicStage::permissions,
                            .code = std::make_error_code(unsupported)})
              .has_value());
    CHECK(read_bytes(target) == "new");
  }
}

TEST_CASE("a mode that cannot be set is an error where it would change",
          "[io][atomic][posix]") {
  const ScratchDir dir;
  const auto target = dir / "out.txt";
  const FaultInjector refused{
      .fail_at = AtomicStage::permissions,
      .code = std::make_error_code(std::errc::operation_not_permitted)};
  // A private file must not become one that others can read.
  make_target(target, private_mode);
  const auto failed =
      mov::io::detail::write_text_atomic(target, writing("new"), refused);
  REQUIRE(not failed.has_value());
  CHECK(file_error_of(failed.error()) == FileError{.op = FileOp::permissions,
                                                   .path = target,
                                                   .ec = refused.code});
  CHECK(read_bytes(target) == "old");
  CHECK(mode_of(target) == private_mode);
  CHECK(entry_names(dir.path()) == std::vector<std::string>{"out.txt"});

  // The mode a new file gets anyway: nothing to set.
  const auto usual = dir / "usual.txt";
  write_bytes(usual, "old");
  CHECK(mov::io::detail::write_text_atomic(usual, writing("new"), refused)
            .has_value());
  CHECK(read_bytes(usual) == "new");
}

TEST_CASE("a target its owner may write but not read is replaced",
          "[io][atomic][posix]") {
  const ScratchDir dir;
  const auto target = dir / "drop.txt";
  make_target(target, perms::owner_write);
  REQUIRE(mov::io::write_file_atomic(target, writing("new")).has_value());
  CHECK(mode_of(target) == perms::owner_write);
  std::filesystem::permissions(target, private_mode);
  CHECK(read_bytes(target) == "new");
}

#endif

// ---- the stop ---------------------------------------------------------------

TEST_CASE("a stop at the last poll, right before the rename, is heard",
          "[io][atomic]") {
  const ScratchDir dir;
  const auto target = dir / "out.txt";
  write_bytes(target, "old");
  int polls = 0;
  const auto stop_at = [&polls](int last) {
    polls = 0;
    return mov::core::StopToken{[&polls, last] { return ++polls == last; }};
  };
  // One poll before the fsync and one after it.
  const auto unsynced = mov::io::detail::write_text_atomic(
      target, writing("new"), FaultInjector{.fail_at = AtomicStage::fsync_file},
      stop_at(0));
  CHECK_FALSE(unsynced.has_value());
  CHECK(polls == 1);
  const auto unrenamed = mov::io::detail::write_text_atomic(
      target, writing("new"), FaultInjector{.fail_at = AtomicStage::rename},
      stop_at(0));
  CHECK_FALSE(unrenamed.has_value());
  CHECK(polls == 2);
  for (const int at : {1, 2}) {
    CAPTURE(at);
    const auto stopped = mov::io::detail::write_text_atomic(
        target, writing("new"), {}, stop_at(at));
    REQUIRE(not stopped.has_value());
    CHECK(std::holds_alternative<mov::io::Cancelled>(stopped.error()));
    CHECK(read_bytes(target) == "old");
    CHECK(entry_names(dir.path()) == std::vector<std::string>{"out.txt"});
  }
}

// ---- what a crash leaves ----------------------------------------------------

TEST_CASE("an abandoned write is removed after a day, and nothing else",
          "[io][atomic]") {
  namespace fs = std::filesystem;
  const ScratchDir dir;
  const auto age = [](const fs::path& path, std::chrono::hours hours) {
    fs::last_write_time(path, fs::file_time_type::clock::now() - hours);
  };
  const auto old_temp = dir / ".mov-0123456789abcdef.tmp";
  const auto recent = dir / ".mov-fedcba9876543210.tmp";
  const auto foreign = dir / ".mov-ABCDEFABCDEFABCD.tmp";
  const auto folder = dir / ".mov-00000000000000aa.tmp";
  for (const auto& path : {old_temp, recent, foreign, dir / "a.csv"}) {
    write_bytes(path, "x");
    age(path, std::chrono::hours{25});
  }
  age(recent, std::chrono::hours{23});
  fs::create_directory(folder);
  age(folder, std::chrono::hours{25});
  mov::io::remove_abandoned_writes(dir / "b.csv");
  CHECK(entry_names(dir.path()) ==
        std::vector<std::string>{folder.filename().string(),
                                 foreign.filename().string(),
                                 recent.filename().string(), "a.csv"});
  // A folder that is not there has nothing to remove.
  mov::io::remove_abandoned_writes(dir / "gone" / "b.csv");
}

// A name need not be text: NTFS takes an unpaired surrogate, on which
// path::u8string throws, and POSIX any byte. Such a file in the folder must not
// stop the sweep, nor the write after it.
TEST_CASE("a file name that is no text does not match a temporary file's",
          "[io][atomic]") {
  // A path's own characters are wide on Windows.
  const auto is_temp_name = [](const std::filesystem::path& name) {
    return mov::io::detail::is_temp_name(name.native());
  };
  CHECK(is_temp_name(".mov-0123456789abcdef.tmp"));
  CHECK_FALSE(is_temp_name(".mov-0123456789abcdeF.tmp"));
  CHECK_FALSE(is_temp_name(".mov-0123456789abcde.tmp"));
  CHECK_FALSE(is_temp_name("a.csv"));
  CHECK_FALSE(is_temp_name(""));
#if defined(_WIN32)
  CHECK_FALSE(is_temp_name(L"a\xD800.csv"));
  // As long as a temporary file's name, and other than ASCII in its digits.
  CHECK_FALSE(is_temp_name(L".mov-0123456789abcde\xD800.tmp"));
  CHECK_FALSE(is_temp_name(L".mov-0123456789abcde\u0131.tmp"));
#else
  CHECK_FALSE(is_temp_name("a\xff.csv"));
  CHECK_FALSE(is_temp_name(".mov-0123456789abcde\xff.tmp"));
#endif
}

TEST_CASE("TempFileGuard removes the file unless released", "[io][atomic]") {
  const ScratchDir dir;
  const auto doomed = dir / "doomed.tmp";
  const auto kept = dir / "kept.tmp";
  write_bytes(doomed, "x");
  write_bytes(kept, "x");
  {
    const mov::io::detail::TempFileGuard guard{doomed};
    CHECK(std::filesystem::exists(doomed));
  }
  CHECK(not std::filesystem::exists(doomed));
  {
    mov::io::detail::TempFileGuard guard{kept};
    guard.release();
  }
  CHECK(std::filesystem::exists(kept));
  // A file that is already gone is not an error.
  {
    const mov::io::detail::TempFileGuard guard{dir / "never_existed.tmp"};
  }
}

TEST_CASE("commit_temp makes a temporary file the target", "[io][atomic]") {
  const ScratchDir dir;
  const auto target = dir / "final.txt";
  const auto temp = dir / "final.txt.tmp";
  write_bytes(target, "old");
  write_bytes(temp, "new");
  REQUIRE(mov::io::detail::commit_temp(target, temp, {}).has_value());
  CHECK(read_bytes(target) == "new");
  CHECK(not std::filesystem::exists(temp));
}

TEST_CASE("commit_temp fails for a temporary file that is not there",
          "[io][atomic]") {
  const ScratchDir dir;
  const auto result =
      mov::io::detail::commit_temp(dir / "final.txt", dir / "missing.tmp", {});
  REQUIRE(not result.has_value());
  CHECK(file_error_of(result.error()).op == FileOp::fsync);
  CHECK(static_cast<bool>(file_error_of(result.error()).ec));
}

TEST_CASE("check_target_replaceable passes what a rename can replace",
          "[io][atomic]") {
  const ScratchDir dir;
  CHECK(mov::io::detail::check_target_replaceable(dir / "absent").has_value());
  write_bytes(dir / "file", "x");
  CHECK(mov::io::detail::check_target_replaceable(dir / "file").has_value());
}

TEST_CASE(
    "write_file_atomic carries single characters, flushes and seeks nothing",
    "[io][atomic]") {
  const ScratchDir dir;
  const auto target = dir / "chars.txt";
  REQUIRE(mov::io::write_file_atomic(target,
                                     [](std::ostream& out) -> TextBodyResult {
                                       out.put('a');
                                       out << 'b' << 'c' << std::flush;
                                       out.put('\n');
                                       out << 42 << ' ' << 1.5 << '\n'
                                           << std::flush;
                                       return {};
                                     })
              .has_value());
  CHECK(read_bytes(target) == "abc\n42 1.5\n");
}

#if defined(_WIN32)
TEST_CASE("a target another program has open is refused, and stays",
          "[io][atomic][windows]") {
  const ScratchDir dir;
  const auto target = dir / "open.csv";
  write_bytes(target, "old");
  // As a spreadsheet opens it: others may read it, not replace it.
  const HANDLE open_elsewhere =
      ::CreateFileW(target.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                    OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  REQUIRE(open_elsewhere != INVALID_HANDLE_VALUE);
  const auto result = mov::io::write_file_atomic(target, writing("new"));
  REQUIRE(::CloseHandle(open_elsewhere) != 0);
  REQUIRE(not result.has_value());
  CHECK(file_error_of(result.error()).op == FileOp::rename);
  CHECK(mov::io::target_refused(result.error()));
  CHECK(read_bytes(target) == "old");
  CHECK(entry_names(dir.path()) == std::vector<std::string>{"open.csv"});
}
#endif

TEST_CASE("only a refused rename is a target refused", "[io][atomic]") {
  const auto error = [](FileOp op, std::errc code) {
    return Error{
        FileError{.op = op, .path = "a.csv", .ec = std::make_error_code(code)}};
  };
  // A read-only target is told apart before anything is written.
  CHECK_FALSE(mov::io::target_refused(
      error(FileOp::open, std::errc::permission_denied)));
  CHECK_FALSE(mov::io::target_refused(
      error(FileOp::rename, std::errc::is_a_directory)));
  CHECK_FALSE(mov::io::target_refused(Error{mov::io::Cancelled{}}));
#if !defined(_WIN32)
  // Elsewhere an open file can be replaced: the refusal has another cause.
  CHECK_FALSE(mov::io::target_refused(
      error(FileOp::rename, std::errc::permission_denied)));
#endif
}

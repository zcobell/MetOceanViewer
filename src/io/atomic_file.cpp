// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/io/detail/atomic_file.hpp"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <expected>
#include <filesystem>
#include <format>
#include <functional>
#include <memory>
#include <optional>
#include <ostream>
#include <random>
#include <streambuf>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <variant>

#include "file_handle.hpp"

#if !defined(_WIN32)
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace mov::io::detail {

namespace {

FileError file_error(FileOp op, const std::filesystem::path& target,
                     std::error_code ec) {
  return FileError{.op = op, .path = target, .ec = ec};
}

// The error just reported by the C library, or `fallback` when it set none
// (callers clear errno before the call, so a stale value cannot leak in).
std::error_code errno_code(std::errc fallback = std::errc::io_error) noexcept {
  return errno != 0 ? std::error_code{errno, std::generic_category()}
                    : std::make_error_code(fallback);
}

// ---- the platform ----------------------------------------------------------

#if defined(_WIN32)

std::error_code last_error_code() noexcept {
  return std::error_code{static_cast<int>(::GetLastError()),
                         std::system_category()};
}

// FlushFileBuffers on the file.
std::error_code fsync_file_path(const std::filesystem::path& file) noexcept {
  const FileHandle handle{
      ::CreateFileW(file.c_str(), GENERIC_WRITE,
                    FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                    nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr)};
  if (not handle.is_open()) {
    return last_error_code();
  }
  return ::FlushFileBuffers(handle.get()) != 0 ? std::error_code{}
                                               : last_error_code();
}

// There is no directory step on Windows: a directory cannot be opened for
// flushing the way a POSIX directory can.
std::error_code fsync_directory_path(const std::filesystem::path&) noexcept {
  return {};
}

// MOVEFILE_REPLACE_EXISTING replaces the target; MOVEFILE_WRITE_THROUGH makes
// the call return only after the move has been flushed to disk, which is the
// durability the POSIX directory fsync gives. A virus scanner or an indexer
// that has the target or the temporary file open makes the move fail
// transiently (ACCESS_DENIED, SHARING_VIOLATION), so it is retried briefly.
std::error_code replace_file(const std::filesystem::path& from,
                             const std::filesystem::path& to) noexcept {
  constexpr int attempts = 5;
  constexpr DWORD pause_ms = 20;
  std::error_code ec;
  for (int attempt = 0; attempt < attempts; ++attempt) {
    if (::MoveFileExW(from.c_str(), to.c_str(),
                      MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) !=
        0) {
      return {};
    }
    const DWORD error = ::GetLastError();
    ec = last_error_code();
    if (error != ERROR_ACCESS_DENIED and error != ERROR_SHARING_VIOLATION) {
      break;
    }
    ::Sleep(pause_ms);  // gate: bounded-retry
  }
  return ec;
}

#else

// macOS fsync does not flush the drive's cache; F_FULLFSYNC does. Only a file
// system that does not know the request (ENOTSUP, EINVAL, ENOTTY) falls back
// to fsync; any other failure of F_FULLFSYNC is a failure.
#if defined(F_FULLFSYNC)
bool full_fsync_unsupported(std::error_code ec) noexcept {
  return ec == std::errc::not_supported or ec == std::errc::invalid_argument or
         ec == std::errc::inappropriate_io_control_operation;
}
#endif

std::error_code fsync_path(const std::filesystem::path& p,
                           int extra_flags) noexcept {
  errno = 0;
  const FileHandle fd{::open(p.c_str(), O_RDONLY | O_CLOEXEC | extra_flags)};
  if (not fd.is_open()) {
    return errno_code();
  }
#if defined(F_FULLFSYNC)
  if (::fcntl(fd.get(), F_FULLFSYNC) == 0) {
    return {};
  }
  if (const std::error_code ec = errno_code(); not full_fsync_unsupported(ec)) {
    return ec;
  }
#endif
  errno = 0;
  return ::fsync(fd.get()) == 0 ? std::error_code{} : errno_code();
}

std::error_code fsync_file_path(const std::filesystem::path& file) noexcept {
  return fsync_path(file, 0);
}

std::error_code fsync_directory_path(
    const std::filesystem::path& dir) noexcept {
  return fsync_path(dir, O_DIRECTORY);
}

std::error_code replace_file(const std::filesystem::path& from,
                             const std::filesystem::path& to) noexcept {
  std::error_code ec;
  std::filesystem::rename(from, to, ec);
  return ec;
}

#endif

// ---- stages ----------------------------------------------------------------

// What to flush after a rename: the directory that holds the target.
std::filesystem::path containing_directory(
    const std::filesystem::path& target) {
  const std::filesystem::path parent = target.parent_path();
  return parent.empty() ? std::filesystem::path{"."} : parent;
}

bool unsupported(std::error_code ec) noexcept {
  return ec == std::errc::not_supported or
         ec == std::errc::operation_not_supported;
}

// What the file system does not implement leaves nothing to do: the fsync of
// a directory, and the mode of a file.
bool exempt(AtomicStage stage, std::error_code ec) noexcept {
  return (stage == AtomicStage::fsync_dir and
          (ec == std::errc::invalid_argument or unsupported(ec))) or
         (stage == AtomicStage::permissions and unsupported(ec));
}

// Runs `operation` for `stage` unless the injector fails it first.
template <class Operation>
std::expected<void, FileError> run_stage(AtomicStage stage, FileOp op,
                                         const std::filesystem::path& target,
                                         const FaultInjector& fault,
                                         const Operation& operation) {
  const std::error_code ec = fault.fails(stage) ? fault.code : operation();
  if (ec and not exempt(stage, ec)) {
    return std::unexpected{file_error(op, target, ec)};
  }
  return {};
}

// The new file keeps the permission bits of the regular file it replaces.
std::expected<void, FileError> copy_permissions(
    const std::filesystem::path& target, const std::filesystem::path& temp,
    const FaultInjector& fault) {
  namespace fs = std::filesystem;
  constexpr fs::perms bits =
      fs::perms::owner_all | fs::perms::group_all | fs::perms::others_all;
  std::error_code ec;
  const fs::file_status existing = fs::status(target, ec);
  if (ec or existing.type() != fs::file_type::regular) {
    return {};  // nothing to preserve
  }
  const fs::perms wanted = existing.permissions() & bits;
  // Not only to save a call: a file system may refuse every chmod, and one
  // that gives each file the same mode has nothing to change.
  if (const fs::file_status made = fs::status(temp, ec);
      not ec and (made.permissions() & bits) == wanted) {
    return {};
  }
  return run_stage(
      AtomicStage::permissions, FileOp::permissions, target, fault, [&] {
        std::error_code failed;
        fs::permissions(temp, wanted, fs::perm_options::replace, failed);
        return failed;
      });
}

// ---- the text stream -------------------------------------------------------

struct FileCloser {
  void operator()(std::FILE* file) const noexcept {
    // The unique_ptr that calls this owns it.
    // NOLINTNEXTLINE(cppcoreguidelines-owning-memory)
    std::fclose(file);
  }
};
using FilePtr = std::unique_ptr<std::FILE, FileCloser>;

// Who may read the new file.
enum class NewFile : std::uint8_t {
  /// The process's default mode (0666 less the umask on POSIX); the commit
  /// then copies the mode of the file replaced.
  default_mode,
  /// POSIX 0600 from creation, kept by the commit (write_private_text_atomic).
  owner_only,
};

// Opens `temp` for writing, failing if it exists (mode "x": O_EXCL on POSIX,
// CREATE_NEW on Windows), in one step: there is no moment at which the name
// is created but not ours. Windows has no mode bits: an owner_only file
// inherits its directory's ACL, as any other.
std::expected<FilePtr, std::error_code> open_exclusive(
    const std::filesystem::path& temp, NewFile mode) {
  errno = 0;
#if defined(_WIN32)
  static_cast<void>(mode);
  // _wfopen_s (not the deprecated _wfopen) returns its error directly.
  std::FILE* raw = nullptr;
  if (const errno_t err = ::_wfopen_s(&raw, temp.c_str(), L"wbx"); err != 0) {
    return std::unexpected{std::error_code{err, std::generic_category()}};
  }
  FilePtr file{raw};
#else
  FilePtr file;
  if (mode == NewFile::owner_only) {
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg): open(2)
    const int fd = ::open(temp.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC,
                          S_IRUSR | S_IWUSR);
    if (fd < 0) {
      return std::unexpected{errno_code()};
    }
    // Exactly 0600, whatever the umask cleared (a umask of 0277 would leave
    // 0400). The file is ours from here: a failure removes it.
    errno = 0;
    if (::fchmod(fd, S_IRUSR | S_IWUSR) == 0) {
      file = FilePtr{::fdopen(fd, "wb")};
    }
    if (file == nullptr) {
      const std::error_code ec = errno_code();
      static_cast<void>(::close(fd));
      static_cast<void>(::unlink(temp.c_str()));
      return std::unexpected{ec};
    }
  } else {
    file = FilePtr{std::fopen(temp.c_str(), "wbx")};
  }
#endif
  if (file == nullptr) {
    return std::unexpected{errno_code()};
  }
  return file;
}

// Closes the file now, to see its error (the last buffered bytes reach the
// file system here, so ENOSPC often appears only now).
std::error_code close_file(FilePtr& file) noexcept {
  errno = 0;
  return std::fclose(file.release()) == 0 ? std::error_code{} : errno_code();
}

// A std::ostream over a stdio file. It has no buffer of its own (stdio
// buffers), and keeps the errno of the first failure so the writer can
// report the real cause.
class StdioStreambuf final : public std::streambuf {
 public:
  explicit StdioStreambuf(std::FILE* file) noexcept : file_{file} {}

  [[nodiscard]] std::error_code error() const noexcept { return error_; }

 protected:
  int_type overflow(int_type ch) override {
    if (traits_type::eq_int_type(ch, traits_type::eof())) {
      return traits_type::not_eof(ch);
    }
    const char c = traits_type::to_char_type(ch);
    return write(&c, 1) == 1 ? ch : traits_type::eof();
  }

  std::streamsize xsputn(const char* data, std::streamsize count) override {
    return write(data, count);
  }

  int sync() override {
    errno = 0;
    if (std::fflush(file_) == 0) {
      return 0;
    }
    remember(errno_code());
    return -1;
  }

 private:
  std::streamsize write(const char* data, std::streamsize count) {
    errno = 0;
    const auto wanted = static_cast<std::size_t>(count);
    const std::size_t written = std::fwrite(data, 1, wanted, file_);
    if (written != wanted) {
      remember(errno_code());
    }
    return static_cast<std::streamsize>(written);
  }

  void remember(std::error_code ec) noexcept {
    if (not error_) {
      error_ = ec;
    }
  }

  std::FILE* file_;
  std::error_code error_;
};

// Stage 2: the body writes; a failed stream is a write error.
std::expected<void, Error> write_body(
    const std::filesystem::path& target, std::FILE* file,
    const std::function<TextBodyResult(std::ostream&)>& body,
    const FaultInjector& fault) {
  StdioStreambuf buffer{file};
  std::ostream out{&buffer};
  if (auto result = body(out); not result) {
    return result;
  }
  out.flush();
  const bool injected = fault.fails(AtomicStage::body);
  if (not out or injected) {
    const std::error_code ec =
        injected ? fault.code
                 : (buffer.error() ? buffer.error()
                                   : std::make_error_code(std::errc::io_error));
    return std::unexpected{Error{file_error(FileOp::write, target, ec)}};
  }
  return {};
}

// Stage 3.
std::expected<void, Error> close_stage(const std::filesystem::path& target,
                                       FilePtr& file,
                                       const FaultInjector& fault) {
  const std::error_code ec = close_file(file);
  if (ec or fault.fails(AtomicStage::close)) {
    return std::unexpected{
        Error{file_error(FileOp::close, target,
                         fault.fails(AtomicStage::close) ? fault.code : ec)}};
  }
  return {};
}

std::uint64_t random_suffix() {
  std::random_device device;
  return (static_cast<std::uint64_t>(device()) << 32U) | device();
}

}  // namespace

std::filesystem::path temp_path_for(
    const std::filesystem::path& target,
    std::optional<std::uint64_t> forced_suffix) {
  const std::uint64_t suffix = forced_suffix ? *forced_suffix : random_suffix();
  return target.parent_path() / std::format(".mov-{:016x}.tmp", suffix);
}

bool is_temp_name(const std::filesystem::path::string_type& name) {
  // One character a digit; everything else is itself.
  constexpr std::string_view pattern = ".mov-0000000000000000.tmp";
  using Unit = std::filesystem::path::value_type;  // char, or wchar_t
  return std::ranges::equal(name, pattern, [](Unit c, char p) {
    if (p != '0') {
      return c == static_cast<Unit>(p);
    }
    return (c >= Unit{'0'} and c <= Unit{'9'}) or
           (c >= Unit{'a'} and c <= Unit{'f'});
  });
}

std::expected<std::filesystem::path, FileError> resolve_links(
    const std::filesystem::path& target) {
  namespace fs = std::filesystem;
  // As many as Linux follows.
  constexpr int max_links = 40;
  fs::path resolved = target;
  for (int links = 0; links <= max_links; ++links) {
    std::error_code ec;
    if (not fs::is_symlink(fs::symlink_status(resolved, ec))) {
      return resolved;  // also where nothing can be seen: the write says why
    }
    const fs::path next = fs::read_symlink(resolved, ec);
    if (ec) {
      return std::unexpected{file_error(FileOp::open, target, ec)};
    }
    // Relative to the link's folder; an absolute one replaces it.
    resolved = resolved.parent_path() / next;
  }
  return std::unexpected{file_error(
      FileOp::open, target,
      std::make_error_code(std::errc::too_many_symbolic_link_levels))};
}

namespace {

void sweep_stale_temps(const std::filesystem::path& target,
                       std::chrono::seconds age) {
  namespace fs = std::filesystem;
  const fs::path dir =
      containing_directory(resolve_links(target).value_or(target));
  std::error_code ec;
  const auto cutoff = fs::file_time_type::clock::now() - age;
  for (fs::directory_iterator it{dir, ec}, end; not ec and it != end;
       it.increment(ec)) {
    std::error_code entry_ec;
    if (not is_temp_name(it->path().filename().native()) or
        not it->is_regular_file(entry_ec) or
        it->last_write_time(entry_ec) > cutoff or entry_ec) {
      continue;
    }
    fs::remove(it->path(), entry_ec);
  }
}

}  // namespace

void remove_stale_temps(const std::filesystem::path& target,
                        std::chrono::seconds age) noexcept {
  try {
    sweep_stale_temps(target, age);
  } catch (...) {
    // The files stay for the next sweep; the write this one precedes must not
    // hear of it.
    return;
  }
}

std::expected<void, FileError> check_target_replaceable(
    const std::filesystem::path& target) {
  namespace fs = std::filesystem;
  std::error_code ec;
  const fs::file_status existing = fs::status(target, ec);
  if (fs::is_directory(existing)) {
    // The rename would refuse it, but only once everything is written.
    return std::unexpected{file_error(
        FileOp::open, target, std::make_error_code(std::errc::is_a_directory))};
  }
  if (ec or existing.type() != fs::file_type::regular) {
    return {};
  }
  if ((existing.permissions() & fs::perms::owner_write) == fs::perms::none) {
    return std::unexpected{
        file_error(FileOp::open, target,
                   std::make_error_code(std::errc::permission_denied))};
  }
  return {};
}

namespace {

std::expected<void, Error> not_stopped(const core::StopToken& stop) {
  if (stop.stop_requested()) {
    return std::unexpected{Error{Cancelled{}}};
  }
  return {};
}

// Stages 4 to 7; an owner_only file keeps the mode it was created with.
std::expected<void, Error> commit(const std::filesystem::path& target,
                                  const std::filesystem::path& temp,
                                  const FaultInjector& fault,
                                  const core::StopToken& stop, NewFile mode) {
  return run_stage(AtomicStage::fsync_file, FileOp::fsync, target, fault,
                   [&temp] { return fsync_file_path(temp); })
      .and_then([&]() -> std::expected<void, FileError> {
        if (mode == NewFile::owner_only) {
          return {};
        }
        return copy_permissions(target, temp, fault);
      })
      .transform_error(lift<Error>)
      .and_then([&] { return not_stopped(stop); })
      .and_then([&] {
        return run_stage(AtomicStage::rename, FileOp::rename, target, fault,
                         [&] { return replace_file(temp, target); })
            .and_then([&] {
              return run_stage(
                  AtomicStage::fsync_dir, FileOp::fsync_dir, target, fault,
                  [&] {
                    return fsync_directory_path(containing_directory(target));
                  });
            })
            .transform_error(lift<Error>);
      });
}

// `target` is no symbolic link (resolve_links).
std::expected<void, Error> write_resolved(
    const std::filesystem::path& target,
    const std::function<TextBodyResult(std::ostream&)>& body,
    const FaultInjector& fault, const core::StopToken& stop, NewFile mode) {
  if (const auto replaceable = check_target_replaceable(target);
      not replaceable) {
    return std::unexpected{Error{replaceable.error()}};
  }
  const std::filesystem::path temp = temp_path_for(target, fault.temp_suffix);
  if (fault.fails(AtomicStage::create)) {
    return std::unexpected{
        Error{file_error(FileOp::create, target, fault.code)}};
  }
  auto opened = open_exclusive(temp, mode);
  if (not opened) {
    return std::unexpected{
        Error{file_error(FileOp::create, target, opened.error())}};
  }
  // Declared before `file`, so the file is closed before it is removed.
  TempFileGuard guard{temp};
  FilePtr file = std::move(*opened);
  auto written =
      write_body(target, file.get(), body, fault)
          .and_then([&] { return close_stage(target, file, fault); })
          .and_then([&] { return not_stopped(stop); })
          .and_then([&] { return commit(target, temp, fault, stop, mode); });
  if (written) {
    guard.release();
  }
  return written;
}

std::expected<void, Error> write_atomic(
    const std::filesystem::path& target,
    const std::function<TextBodyResult(std::ostream&)>& body,
    const FaultInjector& fault, const core::StopToken& stop, NewFile mode) {
  const auto resolved = resolve_links(target);
  if (not resolved) {
    return std::unexpected{Error{resolved.error()}};
  }
  return write_resolved(*resolved, body, fault, stop, mode)
      .transform_error([&](Error error) {
        // The caller knows the file by the name it gave.
        if (auto* file = std::get_if<FileError>(&error);
            file != nullptr and file->path == *resolved) {
          file->path = target;
        }
        return error;
      });
}

}  // namespace

std::expected<void, Error> commit_temp(const std::filesystem::path& target,
                                       const std::filesystem::path& temp,
                                       const FaultInjector& fault,
                                       const core::StopToken& stop) {
  return commit(target, temp, fault, stop, NewFile::default_mode);
}

std::expected<void, Error> write_text_atomic(
    const std::filesystem::path& target,
    const std::function<TextBodyResult(std::ostream&)>& body,
    const FaultInjector& fault, const core::StopToken& stop) {
  return write_atomic(target, body, fault, stop, NewFile::default_mode);
}

std::expected<void, Error> write_private_text_atomic(
    const std::filesystem::path& target,
    const std::function<TextBodyResult(std::ostream&)>& body,
    const FaultInjector& fault) {
  return write_atomic(target, body, fault, {}, NewFile::owner_only);
}

}  // namespace mov::io::detail

// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "system_info.hpp"

#include <QString>

#if defined(__APPLE__)
#include <sys/sysctl.h>
#include <sys/types.h>

#include <array>
#include <cstddef>
#elif defined(_WIN32)
#include <QSettings>
#include <QVariant>
#else
#include <QByteArray>
#include <QFile>
#include <QIODevice>
#include <QList>
#endif

namespace mov::bench {

QString cpu_model() {
#if defined(__APPLE__)
  std::array<char, 256> name{};
  std::size_t size = name.size();
  if (sysctlbyname("machdep.cpu.brand_string", name.data(), &size, nullptr,
                   0) != 0 or
      size == 0) {
    return {};
  }
  // size counts the terminating NUL.
  return QString::fromUtf8(name.data(), static_cast<qsizetype>(size - 1));
#elif defined(_WIN32)
  const QSettings processor{
      QStringLiteral(
          R"(HKEY_LOCAL_MACHINE\HARDWARE\DESCRIPTION\System\CentralProcessor\0)"),
      QSettings::NativeFormat};
  return processor.value(QStringLiteral("ProcessorNameString"))
      .toString()
      .trimmed();
#else
  QFile file{QStringLiteral("/proc/cpuinfo")};
  if (not file.open(QIODevice::ReadOnly | QIODevice::Text)) {
    return {};
  }
  for (const QByteArray& line : file.readAll().split('\n')) {
    if (line.startsWith("model name")) {
      const auto colon = line.indexOf(':');
      return colon < 0 ? QString{}
                       : QString::fromUtf8(line.mid(colon + 1)).trimmed();
    }
  }
  return {};
#endif
}

}  // namespace mov::bench

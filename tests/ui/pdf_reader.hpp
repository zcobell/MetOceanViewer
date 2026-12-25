// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// Reads back what QPdfWriter wrote of one page, for the tests: no PDF library
// is in the toolchain, and Qt's own (Qt Pdf) is not installed. It knows the
// form of Qt's files only.

#include <QByteArray>
#include <QHash>
#include <QList>
#include <QRegularExpression>
#include <QRegularExpressionMatch>
#include <QSizeF>
#include <QString>
#include <QStringList>
#include <QtCore/QtTypes>
#include <QtEndian>
#include <catch2/catch_test_macros.hpp>
#include <ranges>

namespace mov::test {

class PdfReader {
 public:
  /// Fails the test case for bytes that are not such a file.
  explicit PdfReader(const QByteArray& bytes)
      // Latin-1: a character a byte.
      : file_{QString::fromLatin1(bytes)} {
    REQUIRE(bytes.startsWith("%PDF-1."));
    REQUIRE(bytes.trimmed().endsWith("%%EOF"));
    const QString page = object_with(QStringLiteral("/Type /Page\n"));
    content_ = stream_of(reference(page, QStringLiteral("Contents")));
    read_fonts();
  }

  [[nodiscard]] qsizetype pages() const {
    return file_.count(QStringLiteral("/Type /Page\n"));
  }
  /// In points.
  [[nodiscard]] QSizeF page_size() const {
    const auto box =
        match(QStringLiteral(R"(/MediaBox \[0 0 ([\d.]+) ([\d.]+)\])"), file_);
    return {box.captured(1).toDouble(), box.captured(2).toDouble()};
  }
  /// The document's title.
  [[nodiscard]] QString title() const { return info(QStringLiteral("Title")); }
  [[nodiscard]] QString creator() const {
    return info(QStringLiteral("Creator"));
  }

  /// The page's operators.
  [[nodiscard]] const QString& content() const { return content_; }
  /// The whole file, a character a byte.
  [[nodiscard]] const QString& file() const { return file_; }

  /// Each font's name, and whether its glyphs are in the file.
  struct Font {
    QString name;
    bool embedded;
  };
  [[nodiscard]] const QList<Font>& fonts() const { return fonts_; }

  /// The page's texts, one for each that was painted, as a reader copies them.
  [[nodiscard]] QStringList texts() const {
    QStringList out;
    static const QRegularExpression block{
        QStringLiteral(R"(BT\n/(F\d+) [\d.]+ Tf(.*?)ET)"),
        QRegularExpression::DotMatchesEverythingOption};
    static const QRegularExpression shown{QStringLiteral("<([0-9A-F]+)> Tj")};
    for (const auto& text : block.globalMatch(content_)) {
      const QHash<uint, QString>& characters = characters_[text.captured(1)];
      QString line;
      for (const auto& glyphs : shown.globalMatch(text.captured(2))) {
        const QString hex = glyphs.captured(1);
        for (qsizetype i = 0; i + 4 <= hex.size(); i += 4) {
          line += characters.value(hex.mid(i, 4).toUInt(nullptr, 16),
                                   QStringLiteral("<?>"));
        }
      }
      // Qt gives a space's glyph as the tab, which has the same one.
      out.push_back(line.replace(u'\t', u' '));
    }
    return out;
  }

 private:
  [[nodiscard]] static QRegularExpressionMatch match(const QString& pattern,
                                                     const QString& in) {
    const QRegularExpression regex{
        pattern, QRegularExpression::DotMatchesEverythingOption};
    REQUIRE(regex.isValid());
    auto found = regex.match(in);
    INFO(pattern.toStdString());
    REQUIRE(found.hasMatch());
    return found;
  }
  [[nodiscard]] QString info(const QString& key) const {
    // "(þÿ" and UTF-16BE.
    const QByteArray text =
        match(QStringLiteral(R"(/%1 \(\x{FE}\x{FF}(.*?)\)\n)").arg(key), file_)
            .captured(1)
            .toLatin1();
    QString out;
    for (qsizetype i = 0; i + 1 < text.size(); i += 2) {
      out += QChar{qFromBigEndian<char16_t>(text.constData() + i)};
    }
    return out;
  }
  /// "N" of "/key N 0 R".
  [[nodiscard]] static QString reference(const QString& object,
                                         const QString& key) {
    return match(QStringLiteral(R"(/%1 \[?(\d+) 0 R)").arg(key), object)
        .captured(1);
  }
  [[nodiscard]] QString object(const QString& number) const {
    return match(QStringLiteral(R"(\n%1 0 obj\n(.*?)\nendobj)").arg(number),
                 file_)
        .captured(1);
  }
  [[nodiscard]] QString object_with(const QString& text) const {
    const qsizetype at = file_.indexOf(text);
    REQUIRE(at >= 0);
    const qsizetype begin = file_.lastIndexOf(QStringLiteral(" 0 obj\n"), at);
    return file_.sliced(begin,
                        file_.indexOf(QStringLiteral("endobj"), at) - begin);
  }
  [[nodiscard]] QString stream_of(const QString& number) const {
    const auto parts = match(
        QStringLiteral(R"((.*?)\nstream\n(.*)\nendstream)"), object(number));
    QByteArray data = parts.captured(2).toLatin1();
    if (parts.captured(1).contains(QStringLiteral("FlateDecode"))) {
      // qUncompress wants the size first, as a guess.
      QByteArray size(4, '\0');
      qToBigEndian(quint32{1U << 20U}, size.data());
      data = qUncompress(size + data);
      REQUIRE(data.size() > 0);
    }
    return QString::fromLatin1(data);
  }
  void read_fonts() {
    static const QRegularExpression used{
        QStringLiteral(R"(/(F\d+) (\d+) 0 R\n)")};
    for (const auto& font : used.globalMatch(file_)) {
      const QString type0 = object(font.captured(2));
      const QString descendant =
          object(reference(type0, QStringLiteral("DescendantFonts")));
      const QString descriptor =
          object(reference(descendant, QStringLiteral("FontDescriptor")));
      fonts_.push_back(
          {.name =
               match(QStringLiteral(R"(/BaseFont /(\S+))"), type0).captured(1),
           .embedded = descriptor.contains(QStringLiteral("/FontFile2 "))});
      characters_[font.captured(1)] = characters_of(
          stream_of(reference(type0, QStringLiteral("ToUnicode"))));
    }
  }
  [[nodiscard]] static QHash<uint, QString> characters_of(const QString& cmap) {
    static const QRegularExpression range{
        QStringLiteral(R"(<([0-9A-F]{4})> <[0-9A-F]{4}> \[([^\]]*)\])")};
    static const QRegularExpression code{QStringLiteral("<([0-9A-F]+)>")};
    QHash<uint, QString> out;
    for (const auto& found : range.globalMatch(cmap)) {
      uint glyph = found.captured(1).toUInt(nullptr, 16);
      for (const auto& character : code.globalMatch(found.captured(2))) {
        const QByteArray utf16 =
            QByteArray::fromHex(character.captured(1).toLatin1());
        QString text;
        for (qsizetype i = 0; i + 1 < utf16.size(); i += 2) {
          text += QChar{qFromBigEndian<char16_t>(utf16.constData() + i)};
        }
        out[glyph++] = text;
      }
    }
    return out;
  }

  QString file_;
  QString content_;
  QList<Font> fonts_;
  QHash<QString, QHash<uint, QString>> characters_;
};

}  // namespace mov::test

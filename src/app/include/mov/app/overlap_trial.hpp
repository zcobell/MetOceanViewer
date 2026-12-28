// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QObject>
#include <QtCore/QtTypes>

namespace mov::app {

/// A trial (decision 154): how the user picks one of several stations that lie
/// on each other on the map. The owner tries both versions and both clicks,
/// then one of each stays. Every choice of the trial is here, and nothing else
/// asks which it is: MapPointer reads `opensOn`, StationMap.qml `version`, and
/// Settings › Map writes them. For the run only: no setting is saved.
/// Registered for QML by ui as the uncreatable type `OverlapTrial`. GUI thread.
/// Not final: QML's registration derives from it.
class OverlapTrial : public QObject {
  Q_OBJECT
  Q_PROPERTY(mov::app::OverlapTrial::Version version READ version WRITE
                 setVersion NOTIFY versionChanged FINAL)
  Q_PROPERTY(mov::app::OverlapTrial::OpensOn opensOn READ opensOn WRITE
                 setOpensOn NOTIFY opensOnChanged FINAL)

 public:
  enum class Version : quint8 {
    /// A list of the stations, under the selected one's label.
    List,
    /// The stations' discs, fanned out round their point.
    FlyOut,
  };
  Q_ENUM(Version)

  enum class OpensOn : quint8 {
    /// A click selects the topmost station; one more shows the others.
    SecondClick,
    /// Every click where two or more are shows them, and selects none.
    FirstClick,
  };
  Q_ENUM(OpensOn)

  using QObject::QObject;
  OverlapTrial(const OverlapTrial&) = delete;
  OverlapTrial& operator=(const OverlapTrial&) = delete;
  OverlapTrial(OverlapTrial&&) = delete;
  OverlapTrial& operator=(OverlapTrial&&) = delete;
  ~OverlapTrial() override;

  [[nodiscard]] Version version() const noexcept { return version_; }
  void setVersion(Version version);
  [[nodiscard]] OpensOn opensOn() const noexcept { return opens_on_; }
  void setOpensOn(OpensOn opensOn);

 Q_SIGNALS:
  void versionChanged();
  void opensOnChanged();

 private:
  Version version_ = Version::List;
  OpensOn opens_on_ = OpensOn::SecondClick;
};

}  // namespace mov::app

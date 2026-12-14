// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QFuture>
#include <QIcon>
#include <QTemporaryDir>

#include <memory>
#include <optional>

namespace NanoScanStudio::ExternalApps {

enum class Kind { None, Desktop, Program };

struct Target
{
    Kind kind = Kind::None;
    QString value;
    bool operator==(const Target &) const = default;
};

struct Application
{
    Target target;
    QString name;
    QIcon icon;
};

enum class LaunchError { None, Unavailable, Portal, Launch };

Target configuredTarget();
void setConfiguredTarget(const Target &target);
std::optional<Application> application(const Target &target);
QList<Application> installedApplications();

std::shared_ptr<QTemporaryDir> createHandoff();
QString handoffPath(const QTemporaryDir &directory);
void cleanOldHandoffs();
QFuture<LaunchError> launch(const Target &target, std::shared_ptr<QTemporaryDir> directory);

} // namespace NanoScanStudio::ExternalApps

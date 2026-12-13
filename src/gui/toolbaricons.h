// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QString>

class QAbstractButton;
class QAction;
class QWidget;

namespace NanoScanStudio::ToolbarIcons {

void set(QAbstractButton *button, QLatin1StringView name);
void set(QAction *action, QWidget *toolbar, QLatin1StringView name);

} // namespace NanoScanStudio::ToolbarIcons

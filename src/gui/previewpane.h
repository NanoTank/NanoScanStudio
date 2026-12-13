// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QWidget>

namespace NanoScanStudio {

class PreviewPane final : public QWidget
{
    Q_OBJECT

public:
    explicit PreviewPane(QWidget *parent = nullptr);
};

} // namespace NanoScanStudio

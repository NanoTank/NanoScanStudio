// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QWidget>

namespace NanoScanStudio {

class ScanView final : public QWidget
{
    Q_OBJECT

public:
    enum class Kind { Preview, Result };

    explicit ScanView(Kind kind, QWidget *parent = nullptr);

private:
    QWidget *createToolbar(Kind kind);
};

} // namespace NanoScanStudio

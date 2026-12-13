// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "imagehistogram.h"

#include <QFutureWatcher>
#include <QWidget>

class QComboBox;
class QLabel;

namespace NanoScanStudio {

class HistogramPlot;

class ImageDiagnostics final : public QWidget
{
    Q_OBJECT

public:
    explicit ImageDiagnostics(QWidget *parent = nullptr);
    ~ImageDiagnostics() override;
    void setPage(Capture::PageRef page);

protected:
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;

private:
    void start();
    void finished();
    void updatePlot();
    void updateClipping();

    Capture::PageRef m_page;
    ImageHistogram::Result m_histogram;
    QFutureWatcher<ImageHistogram::Result> *m_task = nullptr;
    std::shared_ptr<std::atomic_bool> m_cancelled;
    QComboBox *m_channel;
    QLabel *m_status;
    QWidget *m_clipping;
    std::array<QLabel *, 3> m_channels;
    std::array<QLabel *, 3> m_black;
    std::array<QLabel *, 3> m_white;
    HistogramPlot *m_plot;
    bool m_failed = false;
};

} // namespace NanoScanStudio

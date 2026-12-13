// SPDX-License-Identifier: GPL-3.0-or-later
#include "imagediagnostics.h"

#include <QComboBox>
#include <QFrame>
#include <QGridLayout>
#include <QLabel>
#include <QPainter>
#include <QPainterPath>
#include <QPromise>
#include <QSignalBlocker>
#include <QThreadPool>

#include <algorithm>
#include <utility>

namespace NanoScanStudio {
namespace {

using namespace Qt::StringLiterals;
using ImageHistogram::Channel;

constexpr int PlotBins = 256;
constexpr int RgbOverlay = -1;

QThreadPool &diagnosticsPool()
{
    // Keep source-wide reads off the tile renderer's pool.
    static const auto pool = [] {
        auto threads = std::make_unique<QThreadPool>();
        threads->setMaxThreadCount(1);
        threads->setExpiryTimeout(2000);
        threads->setThreadPriority(QThread::LowPriority);
        return threads;
    }();
    return *pool;
}

QString percentage(quint64 count, quint64 pixels, const QLocale &locale)
{
    const double value = 100.0 * double(count) / double(pixels);
    if (count > 0 && value < 0.01)
        return u"<"_s + locale.toString(0.01, 'f', 2);
    if (count < pixels && value > 99.99)
        return u">"_s + locale.toString(99.99, 'f', 2);
    return locale.toString(value, 'f', 2);
}

} // namespace

class HistogramPlot final : public QFrame
{
public:
    explicit HistogramPlot(QWidget *parent) : QFrame(parent)
    {
        setObjectName(u"histogramPlot"_s);
        setFrameShape(QFrame::StyledPanel);
        setAutoFillBackground(true);
        setBackgroundRole(QPalette::Base);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
        setMinimumSize(125, 95);
    }

    void setHistogram(const ImageHistogram::Histogram *histogram, int channel)
    {
        m_seriesCount = histogram ? (channel == RgbOverlay ? 3 : 1) : 0;
        m_peak = 0;
        for (int i = 0; i < m_seriesCount; ++i) {
            const auto view = channel == RgbOverlay ? Channel(i) : Channel(channel);
            const auto &native = histogram->bins(view);
            auto &display = m_series[i];
            display.fill(0);
            m_colors[i] = view;
            m_maximum = int(native.size()) - 1;
            for (size_t sample = 0; sample < native.size(); ++sample) {
                const auto bin = native.size() == 2 ? sample * (PlotBins - 1) : sample * PlotBins / native.size();
                display[bin] += native[sample];
            }
            m_peak = std::max(m_peak, *std::ranges::max_element(display));
        }
        update();
    }

protected:
    void paintEvent(QPaintEvent *event) override
    {
        QFrame::paintEvent(event);
        if (!m_peak)
            return;
        QPainter painter(this);
        painter.setClipRect(contentsRect());
        const auto font = painter.fontMetrics();
        const QRectF plot = contentsRect().adjusted(7, font.height() + 5, -7, -font.height() - 3);
        if (plot.isEmpty())
            return;
        const auto last = locale().toString(m_maximum);
        const auto peak = locale().toString(m_peak);
        painter.setPen(palette().color(QPalette::Text));
        painter.drawText(QPointF(plot.left(), plot.bottom() + font.ascent() + 2), locale().toString(0));
        painter.drawText(QPointF(plot.right() - font.horizontalAdvance(last), plot.bottom() + font.ascent() + 2), last);
        painter.drawText(QPointF(plot.left(), plot.top() - font.descent() - 2), peak);
        painter.setPen(palette().color(QPalette::Mid));
        painter.drawLine(plot.bottomLeft(), plot.bottomRight());

        const bool dark = palette().color(QPalette::Base).lightness() < 128;
        const std::array colors = dark ? std::array{QColor(255, 123, 111), QColor(111, 218, 147), QColor(125, 173, 255)}
            : std::array{QColor(166, 42, 33), QColor(21, 112, 62), QColor(38, 81, 158)};
        const qreal step = plot.width() / PlotBins;
        for (int i = 0; i < m_seriesCount; ++i) {
            QPainterPath path;
            path.moveTo(plot.bottomLeft());
            for (int bin = 0; bin < PlotBins; ++bin) {
                const qreal x = plot.left() + bin * step;
                const qreal y = plot.bottom() - plot.height() * (qreal(m_series[i][bin]) / m_peak);
                path.lineTo(x, y);
                path.lineTo(x + step, y);
            }
            path.lineTo(plot.bottomRight());
            const auto channel = m_colors[i];
            const auto line = channel <= Channel::Blue ? colors[size_t(channel)] : palette().color(QPalette::Text);
            auto fill = line;
            fill.setAlpha(63);
            painter.fillPath(path, fill);
            painter.setPen(line);
            painter.drawPath(path);
        }
    }

private:
    std::array<std::array<quint64, PlotBins>, 3> m_series{};
    std::array<Channel, 3> m_colors{};
    int m_seriesCount = 0;
    int m_maximum = 0;
    quint64 m_peak = 0;
};

ImageDiagnostics::ImageDiagnostics(QWidget *parent)
    : QWidget(parent)
    , m_channel(new QComboBox(this))
    , m_status(new QLabel(this))
    , m_clipping(new QWidget(this))
    , m_plot(new HistogramPlot(this))
{
    setObjectName(u"imageDiagnostics"_s);
    auto *row = new QHBoxLayout(this);
    row->setContentsMargins(2, 2, 2, 2);
    auto *controls = new QVBoxLayout;
    controls->setSpacing(3);
    row->addLayout(controls);
    row->addWidget(m_plot, 1);
    m_plot->setAccessibleName(tr("Histogram"));
    m_plot->setToolTip(tr("The horizontal axis shows sample levels. The vertical axis shows counts per displayed bin "
                          "on a linear scale. The display groups adjacent 16-bit levels."));
    m_channel->setObjectName(u"histogramChannel"_s);
    m_channel->setAccessibleName(tr("Histogram channel"));
    m_channel->setToolTip(tr("Choose which source channels to show. Brightness uses weighted RGB sample values."));
    controls->addWidget(m_channel);
    m_status->setObjectName(u"histogramStatus"_s);
    m_status->setWordWrap(true);
    controls->addWidget(m_status);
    controls->addWidget(m_clipping);
    controls->addStretch(1);

    auto *grid = new QGridLayout(m_clipping);
    grid->setContentsMargins(0, 0, 0, 0);
    grid->setVerticalSpacing(2);
    auto *black = new QLabel(tr("Black (%)"), m_clipping);
    auto *white = new QLabel(tr("White (%)"), m_clipping);
    const auto explanation = tr("Black and white are the percentages of pixels at the native minimum and maximum "
                                "in each channel. Both levels are expected in binary scans. Pure tones can be intentional.");
    m_clipping->setToolTip(explanation);
    grid->addWidget(black, 0, 1, Qt::AlignRight);
    grid->addWidget(white, 0, 2, Qt::AlignRight);
    for (size_t i = 0; i < m_channels.size(); ++i) {
        m_channels[i] = new QLabel(m_clipping);
        m_black[i] = new QLabel(m_clipping);
        m_white[i] = new QLabel(m_clipping);
        m_black[i]->setTextFormat(Qt::PlainText);
        m_white[i]->setTextFormat(Qt::PlainText);
        m_black[i]->setObjectName(u"blackClipping%1"_s.arg(i));
        m_white[i]->setObjectName(u"whiteClipping%1"_s.arg(i));
        grid->addWidget(m_channels[i], int(i) + 1, 0);
        grid->addWidget(m_black[i], int(i) + 1, 1, Qt::AlignRight);
        grid->addWidget(m_white[i], int(i) + 1, 2, Qt::AlignRight);
    }
    connect(m_channel, &QComboBox::currentIndexChanged, this, &ImageDiagnostics::updatePlot);
    m_clipping->hide();
    m_channel->setEnabled(false);
    hide();
}

ImageDiagnostics::~ImageDiagnostics()
{
    if (m_cancelled)
        m_cancelled->store(true, std::memory_order_relaxed);
}

void ImageDiagnostics::setPage(Capture::PageRef page)
{
    if (m_page == page)
        return;
    if (m_cancelled)
        m_cancelled->store(true, std::memory_order_relaxed);
    m_page = std::move(page);
    m_histogram.reset();
    m_failed = false;
    const QSignalBlocker updating(m_channel);
    const auto previous = m_channel->currentData();
    m_channel->clear();
    if (m_page && m_page->image().frames.front().format != Capture::Format::Gray) {
        m_channel->addItem(tr("RGB"), RgbOverlay);
        m_channel->addItem(tr("Red"), int(Channel::Red));
        m_channel->addItem(tr("Green"), int(Channel::Green));
        m_channel->addItem(tr("Blue"), int(Channel::Blue));
        m_channel->addItem(tr("Brightness (Y′)"), int(Channel::Brightness));
        m_channel->setCurrentIndex(qMax(0, m_channel->findData(previous)));
    } else if (m_page) {
        m_channel->addItem(tr("Grayscale"), int(Channel::Gray));
    }
    updatePlot();
    updateClipping();
    start();
}

void ImageDiagnostics::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    start();
}

void ImageDiagnostics::hideEvent(QHideEvent *event)
{
    if (m_cancelled)
        m_cancelled->store(true, std::memory_order_relaxed);
    QWidget::hideEvent(event);
}

void ImageDiagnostics::start()
{
    if (!isVisible() || !m_page || m_histogram || m_failed || m_cancelled)
        return;

    m_cancelled = std::make_shared<std::atomic_bool>(false);
    auto promise = std::make_shared<QPromise<ImageHistogram::Result>>();
    promise->start();
    m_task = new QFutureWatcher<ImageHistogram::Result>(this);
    connect(m_task, &QFutureWatcher<ImageHistogram::Result>::finished, this, &ImageDiagnostics::finished);
    m_task->setFuture(promise->future());
    diagnosticsPool().start([promise, page = m_page, cancelled = m_cancelled] {
        promise->addResult(ImageHistogram::calculate(*page, *cancelled));
        promise->finish();
    });
}

void ImageDiagnostics::finished()
{
    auto histogram = m_task->result();
    m_task->deleteLater();
    m_task = nullptr;
    const bool obsolete = m_cancelled->load(std::memory_order_relaxed);
    m_cancelled.reset();
    if (!obsolete) {
        m_histogram = std::move(histogram);
        m_failed = !m_histogram;
        updatePlot();
        updateClipping();
    }
    start();
}

void ImageDiagnostics::updatePlot()
{
    m_plot->setHistogram(m_histogram.get(), m_channel->currentData().toInt());
}

void ImageDiagnostics::updateClipping()
{
    m_channel->setEnabled(bool(m_histogram));
    m_clipping->setVisible(bool(m_histogram));
    m_status->setVisible(!m_histogram && bool(m_page));
    if (!m_histogram) {
        m_status->setText(m_failed ? tr("Could not read the scan for analysis.") : tr("Calculating histogram…"));
        for (auto *label : m_black)
            label->clear();
        for (auto *label : m_white)
            label->clear();
        return;
    }

    const bool color = m_histogram->isColor();
    const QStringList names{color ? tr("Red") : tr("Grayscale"), tr("Green"), tr("Blue")};
    const auto format = locale();
    for (size_t i = 0; i < m_channels.size(); ++i) {
        const bool visible = color || i == 0;
        m_channels[i]->setVisible(visible);
        m_black[i]->setVisible(visible);
        m_white[i]->setVisible(visible);
        if (!visible)
            continue;
        const auto &bins = m_histogram->bins(color ? Channel(i) : Channel::Gray);
        const auto countTip = [&](quint64 count, size_t level) {
            return tr("%L1 of %L2 pixels at native level %L3. Pure tones can be intentional.")
                .arg(count).arg(m_histogram->pixels).arg(qulonglong(level));
        };
        m_channels[i]->setText(names[i]);
        m_black[i]->setText(percentage(bins.front(), m_histogram->pixels, format));
        m_black[i]->setToolTip(countTip(bins.front(), 0));
        m_black[i]->setAccessibleName(tr("%1 black (%)").arg(names[i]));
        m_white[i]->setText(percentage(bins.back(), m_histogram->pixels, format));
        m_white[i]->setToolTip(countTip(bins.back(), bins.size() - 1));
        m_white[i]->setAccessibleName(tr("%1 white (%)").arg(names[i]));
    }
}

} // namespace NanoScanStudio

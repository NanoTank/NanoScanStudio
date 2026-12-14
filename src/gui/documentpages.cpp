// SPDX-License-Identifier: GPL-3.0-or-later
#include "documentpages.h"

#include "imagetile.h"
#include "toolbaricons.h"

#include <QBoxLayout>
#include <QListWidget>
#include <QPromise>
#include <QSignalBlocker>
#include <QThreadPool>
#include <QToolButton>
#include <QTransform>

namespace NanoScanStudio {
namespace {

using namespace Qt::StringLiterals;

constexpr int ThumbnailSide = 96;

} // namespace

DocumentPages::DocumentPages(QWidget *parent)
    : QWidget(parent)
{
    setObjectName(u"pdfPagesPanel"_s);
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    m_list = new QListWidget(this);
    m_list->setObjectName(u"pdfPageList"_s);
    m_list->setAccessibleName(tr("PDF pages"));
    m_list->setIconSize(QSize(ThumbnailSide, ThumbnailSide));
    m_list->setUniformItemSizes(true);
    m_list->setMinimumWidth(ThumbnailSide + 48);
    m_list->setMaximumWidth(ThumbnailSide + 92);
    layout->addWidget(m_list, 1);

    auto *commands = new QHBoxLayout;
    const auto button = [this, commands](const QString &name, const QString &label, QLatin1StringView icon) {
        auto *tool = new QToolButton(this);
        tool->setObjectName(name);
        tool->setAccessibleName(label);
        tool->setToolTip(label);
        ToolbarIcons::set(tool, icon);
        commands->addWidget(tool);
        return tool;
    };
    m_up = button(u"pdfMovePageUp"_s, tr("Move page up"), "page-up"_L1);
    m_down = button(u"pdfMovePageDown"_s, tr("Move page down"), "page-down"_L1);
    m_rotate = button(u"pdfRotatePage"_s, tr("Rotate page clockwise by 90 degrees"), "rotate-page"_L1);
    m_remove = button(u"pdfRemovePage"_s, tr("Remove page"), "discard"_L1);
    commands->addStretch();
    layout->addLayout(commands);

    connect(m_up, &QToolButton::clicked, this, [this] { moveCurrent(-1); });
    connect(m_down, &QToolButton::clicked, this, [this] { moveCurrent(1); });
    connect(m_rotate, &QToolButton::clicked, this, &DocumentPages::rotateCurrent);
    connect(m_remove, &QToolButton::clicked, this, &DocumentPages::removeRequested);
    connect(m_list, &QListWidget::currentRowChanged, this, [this] {
        updateCommands();
        emit selectionChanged();
    });
    connect(&m_thumbnail, &QFutureWatcher<QImage>::finished, this, &DocumentPages::finishThumbnail);
    updateCommands();
}

DocumentPages::~DocumentPages()
{
    if (m_thumbnailCancelled)
        m_thumbnailCancelled->store(true);
}

PdfExport::Page DocumentPages::current() const
{
    const int row = m_list->currentRow();
    return row >= 0 ? m_entries.at(row).page : PdfExport::Page{};
}

QList<PdfExport::Page> DocumentPages::pages() const
{
    QList<PdfExport::Page> result;
    result.reserve(m_entries.size());
    for (const auto &entry : m_entries)
        result.append(entry.page);
    return result;
}

void DocumentPages::append(Capture::PageRef page)
{
    m_entries.append(Entry{{std::move(page), 0}, {}});
    auto *item = new QListWidgetItem(tr("Page %1").arg(count()), m_list);
    item->setSizeHint(QSize(0, ThumbnailSide + 8));
    m_list->setCurrentRow(count() - 1);
    startThumbnail();
    emit documentChanged();
}

void DocumentPages::replaceSource(Capture::PageRef page)
{
    const int row = m_list->currentRow();
    if (row >= 0) {
        m_entries[row].page.source = std::move(page);
        emit documentChanged();
    }
}

void DocumentPages::removeCurrent()
{
    const int row = m_list->currentRow();
    if (row < 0)
        return;
    if (m_thumbnailCancelled && m_thumbnailSource.lock() == m_entries.at(row).page.source)
        m_thumbnailCancelled->store(true);
    {
        const QSignalBlocker blocked(m_list);
        m_entries.removeAt(row);
        delete m_list->takeItem(row);
        m_list->setCurrentRow(qMin(row, count() - 1));
    }
    updateItems();
    emit selectionChanged();
    emit documentChanged();
}

void DocumentPages::clear()
{
    if (m_thumbnailCancelled)
        m_thumbnailCancelled->store(true);
    const QSignalBlocker blocked(m_list);
    m_list->clear();
    m_entries.clear();
    updateCommands();
}

void DocumentPages::moveCurrent(int by)
{
    const int row = m_list->currentRow();
    const int next = row + by;
    if (row < 0 || next < 0 || next >= count())
        return;
    {
        const QSignalBlocker blocked(m_list);
        m_entries.move(row, next);
        m_list->insertItem(next, m_list->takeItem(row));
        m_list->setCurrentRow(next);
    }
    updateItems();
    emit documentChanged();
}

void DocumentPages::rotateCurrent()
{
    const int row = m_list->currentRow();
    if (row < 0)
        return;
    auto &turns = m_entries[row].page.clockwiseTurns;
    turns = (turns + 1) % 4;
    refreshThumbnail(row);
    emit selectionChanged();
    emit documentChanged();
}

void DocumentPages::updateItems()
{
    for (int i = 0; i < count(); ++i)
        m_list->item(i)->setText(tr("Page %1").arg(i + 1));
    updateCommands();
}

void DocumentPages::updateCommands()
{
    const int row = m_list->currentRow();
    m_up->setEnabled(row > 0);
    m_down->setEnabled(row >= 0 && row < count() - 1);
    m_rotate->setEnabled(row >= 0);
    m_remove->setEnabled(row >= 0);
}

void DocumentPages::refreshThumbnail(int row)
{
    const auto &entry = m_entries.at(row);
    if (!entry.thumbnail || entry.thumbnail->isNull())
        return;
    const auto image = entry.thumbnail->transformed(QTransform().rotate(entry.page.clockwiseTurns * 90));
    m_list->item(row)->setIcon(QIcon(QPixmap::fromImage(image)));
}

void DocumentPages::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    startThumbnail();
}

void DocumentPages::startThumbnail()
{
    if (!isVisible() || m_thumbnailCancelled)
        return;
    for (const auto &entry : std::as_const(m_entries)) {
        if (entry.thumbnail)
            continue;
        const auto page = entry.page.source;
        const auto &frame = page->image().frames.front();
        const auto step = (qMax(qint64(frame.width), frame.height()) + ThumbnailSide - 1) / ThumbnailSide;
        const ImageDisplay::Tile tile{0, 0, qMin(qint64(frame.width), step), qMin(frame.height(), step)};
        m_thumbnailSource = page;
        m_thumbnailCancelled = std::make_shared<std::atomic_bool>(false);
        auto promise = std::make_shared<QPromise<QImage>>();
        promise->start();
        m_thumbnail.setFuture(promise->future());
        QThreadPool::globalInstance()->start([page, tile, promise, cancelled = m_thumbnailCancelled] {
            promise->addResult(ImageDisplay::renderTile(*page, tile, *cancelled));
            promise->finish();
        });
        return;
    }
}

void DocumentPages::finishThumbnail()
{
    const auto page = m_thumbnailSource.lock();
    if (page && !m_thumbnailCancelled->load()) {
        for (int row = 0; row < count(); ++row) {
            if (m_entries.at(row).page.source->target() == page->target()) {
                m_entries[row].thumbnail = m_thumbnail.result();
                refreshThumbnail(row);
            }
        }
    }
    m_thumbnailSource.reset();
    m_thumbnailCancelled.reset();
    startThumbnail();
}

} // namespace NanoScanStudio

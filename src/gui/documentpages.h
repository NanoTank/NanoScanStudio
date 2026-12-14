// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "pdfexport.h"

#include <QFutureWatcher>
#include <QImage>
#include <QWidget>

class QListWidget;
class QToolButton;

namespace NanoScanStudio {

class DocumentPages final : public QWidget
{
    Q_OBJECT

public:
    explicit DocumentPages(QWidget *parent = nullptr);
    ~DocumentPages() override;
    int count() const { return int(m_entries.size()); }
    QList<PdfExport::Page> pages() const;
    PdfExport::Page current() const;
    void append(Capture::PageRef page);
    void replaceSource(Capture::PageRef page);
    void removeCurrent();
    void clear();

signals:
    void selectionChanged();
    void documentChanged();
    void removeRequested();

protected:
    void showEvent(QShowEvent *event) override;

private:
    struct Entry
    {
        PdfExport::Page page;
        std::optional<QImage> thumbnail;
    };

    void updateItems();
    void updateCommands();
    void moveCurrent(int by);
    void rotateCurrent();
    void refreshThumbnail(int row);
    void startThumbnail();
    void finishThumbnail();

    QList<Entry> m_entries;
    QListWidget *m_list;
    QToolButton *m_up;
    QToolButton *m_down;
    QToolButton *m_rotate;
    QToolButton *m_remove;
    QFutureWatcher<QImage> m_thumbnail;
    std::weak_ptr<const Capture::Page> m_thumbnailSource;
    std::shared_ptr<std::atomic_bool> m_thumbnailCancelled;
};

} // namespace NanoScanStudio

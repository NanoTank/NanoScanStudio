// SPDX-License-Identifier: GPL-3.0-or-later
#include "scannerdialog.h"

#include "scannersession.h"

#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QSignalBlocker>
#include <QVBoxLayout>

#include <algorithm>

namespace NanoScanStudio {
namespace {

using namespace Qt::StringLiterals;

QString selectedId(const QListWidget *list)
{
    const auto *item = list->currentItem();
    return item ? item->data(Qt::UserRole).toString() : QString{};
}

void populate(QListWidget *list, const QList<ScannerDevice> &devices, const QString &selection)
{
    const QSignalBlocker blocker(list);
    list->clear();
    for (const auto &device : devices) {
        auto *item = new QListWidgetItem(device.name, list);
        item->setData(Qt::UserRole, device.id);
        if (device.id == selection)
            list->setCurrentItem(item);
    }
}

} // namespace

ScannerDialog::ScannerDialog(ScannerSession &session, QWidget *parent)
    : QDialog(parent)
    , m_session(session)
    , m_found(new QListWidget(this))
    , m_known(new QListWidget(this))
    , m_status(new QLabel(this))
    , m_search(new QPushButton(tr("&Search"), this))
    , m_add(new QPushButton(tr("&Add"), this))
    , m_select(new QPushButton(tr("&Use scanner"), this))
    , m_rename(new QPushButton(tr("Re&name…"), this))
    , m_remove(new QPushButton(tr("&Remove"), this))
    , m_reconnect(new QPushButton(tr("Re&connect"), this))
{
    setWindowTitle(tr("Manage scanners"));
    setObjectName(u"scannerDialog"_s);
    setAttribute(Qt::WA_DeleteOnClose);
    resize(620, 340);

    auto *layout = new QVBoxLayout(this);
    auto *panels = new QHBoxLayout;
    auto *foundPanel = new QVBoxLayout;
    auto *knownPanel = new QVBoxLayout;

    m_found->setObjectName(u"discoveredScanners"_s);
    m_found->setAccessibleName(tr("Search results"));
    m_known->setObjectName(u"knownScanners"_s);
    m_known->setAccessibleName(tr("Known scanners"));
    m_search->setObjectName(u"searchScanners"_s);
    m_add->setObjectName(u"addScanner"_s);
    m_select->setObjectName(u"selectScanner"_s);
    m_rename->setObjectName(u"renameScanner"_s);
    m_remove->setObjectName(u"removeScanner"_s);
    m_reconnect->setObjectName(u"reconnectScanner"_s);
    m_status->setTextFormat(Qt::PlainText);
    m_status->setWordWrap(true);

    foundPanel->addWidget(new QLabel(tr("Search results"), this));
    foundPanel->addWidget(m_found, 1);
    auto *foundActions = new QHBoxLayout;
    foundActions->addWidget(m_search);
    foundActions->addWidget(m_add);
    foundActions->addStretch();
    foundPanel->addLayout(foundActions);

    knownPanel->addWidget(new QLabel(tr("Known scanners"), this));
    knownPanel->addWidget(m_known, 1);
    auto *knownActions = new QHBoxLayout;
    knownActions->addWidget(m_select);
    knownActions->addWidget(m_rename);
    knownActions->addWidget(m_remove);
    knownPanel->addLayout(knownActions);

    panels->addLayout(foundPanel, 1);
    panels->addLayout(knownPanel, 1);
    layout->addLayout(panels, 1);
    layout->addWidget(m_status);
    auto *footer = new QDialogButtonBox(QDialogButtonBox::Close, this);
    footer->addButton(m_reconnect, QDialogButtonBox::ActionRole);
    layout->addWidget(footer);

    connect(footer, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(m_search, &QPushButton::clicked, this, [this] {
        m_searched = true;
        m_session.discover();
    });
    connect(m_reconnect, &QPushButton::clicked, &m_session, &ScannerSession::reconnect);
    connect(m_add, &QPushButton::clicked, this, [this] { m_session.add(selectedId(m_found)); });
    connect(m_select, &QPushButton::clicked, this, [this] {
        m_session.select(selectedId(m_known));
        accept();
    });
    connect(m_remove, &QPushButton::clicked, this, [this] { m_session.remove(selectedId(m_known)); });
    connect(m_rename, &QPushButton::clicked, this, [this] {
        const auto *item = m_known->currentItem();
        if (!item)
            return;
        const auto id = selectedId(m_known);
        auto *input = new QInputDialog(this);
        input->setObjectName(u"scannerNameDialog"_s);
        input->setAttribute(Qt::WA_DeleteOnClose);
        input->setInputMode(QInputDialog::TextInput);
        input->setWindowTitle(tr("Rename scanner"));
        input->setLabelText(tr("Scanner name"));
        input->setTextValue(item->text());
        connect(input, &QInputDialog::textValueSelected, this, [this, id](const QString &name) {
            m_session.rename(id, name);
        });
        input->open();
    });
    connect(m_found, &QListWidget::currentItemChanged, this, &ScannerDialog::updateActions);
    connect(m_known, &QListWidget::currentItemChanged, this, &ScannerDialog::updateActions);
    connect(&m_session, &ScannerSession::devicesChanged, this, &ScannerDialog::rebuildLists);
    connect(&m_session, &ScannerSession::changed, this, &ScannerDialog::updateActions);
    rebuildLists();
    m_search->setFocus();
}

void ScannerDialog::rebuildLists()
{
    const auto prior = selectedId(m_known);
    const auto found = selectedId(m_found);
    const bool registered = std::ranges::any_of(m_session.known(), [&](const ScannerDevice &device) {
        return device.id == found;
    });
    populate(m_found, m_session.discovered(), found);
    populate(m_known, m_session.known(), prior.isEmpty() || registered ? m_session.selected() : prior);
    updateActions();
}

void ScannerDialog::updateActions()
{
    const auto found = selectedId(m_found);
    const bool registered = std::ranges::any_of(m_session.known(), [&](const ScannerDevice &device) {
        return device.id == found;
    });
    const bool known = !selectedId(m_known).isEmpty();
    const bool ready = m_session.available();
    m_search->setEnabled(ready);
    m_add->setEnabled(ready && !found.isEmpty() && !registered);
    m_select->setEnabled(ready && known);
    m_remove->setEnabled(ready && known);
    m_rename->setEnabled(known);
    m_reconnect->setEnabled(ready && !m_session.selected().isEmpty());
    m_status->setText(!m_searched && m_session.known().isEmpty() && ready
                     ? tr("Search for scanners, then select a result and choose Add.") : m_session.status());
}

} // namespace NanoScanStudio

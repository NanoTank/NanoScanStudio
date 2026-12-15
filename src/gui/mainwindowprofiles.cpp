// SPDX-License-Identifier: GPL-3.0-or-later
#include "mainwindow.h"
#include "documentpages.h"
#include "documentpages.h"

#include "scangeometry.h"
#include "scanview.h"
#include "toolbaricons.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QToolButton>
#include <QUuid>

#include <cmath>
#include <utility>

namespace NanoScanStudio {

using namespace Qt::StringLiterals;

QWidget *MainWindow::createProfileRow(QWidget *parent)
{
    auto *row = new QWidget(parent);
    auto *layout = new QHBoxLayout(row);
    layout->setContentsMargins(0, 0, 0, 0);
    m_profilePicker = new QComboBox(row);
    m_profilePicker->setObjectName(u"scanProfilePicker"_s);
    m_profilePicker->setAccessibleName(tr("Scan profile"));
    m_profilePicker->setToolTip(tr("Apply saved settings to the connected scanner."));
    m_profilePicker->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    m_profilePicker->setMinimumContentsLength(12);
    layout->addWidget(m_profilePicker, 1);

    m_profileMenu = new QToolButton(row);
    m_profileMenu->setObjectName(u"scanProfileMenu"_s);
    m_profileMenu->setAccessibleName(tr("Manage scan profiles"));
    m_profileMenu->setToolTip(tr("Manage scan profiles"));
    ToolbarIcons::set(m_profileMenu, "settings"_L1);
    auto *menu = new QMenu(m_profileMenu);
    const auto add = [this, menu](const QString &text, const QString &name, ProfileAction action) {
        auto *item = menu->addAction(text);
        item->setObjectName(name);
        connect(item, &QAction::triggered, this, [this, action] { manageProfile(action); });
        return item;
    };
    auto *create = add(tr("Create from current settings…"), u"createScanProfile"_s, ProfileAction::Create);
    auto *update = add(tr("Update from current settings"), u"updateScanProfile"_s, ProfileAction::Update);
    auto *rename = add(tr("Rename…"), u"renameScanProfile"_s, ProfileAction::Rename);
    auto *duplicate = add(tr("Duplicate…"), u"duplicateScanProfile"_s, ProfileAction::Duplicate);
    auto *remove = add(tr("Delete…"), u"deleteScanProfile"_s, ProfileAction::Remove);
    menu->addSeparator();
    auto *setDefault = menu->addAction(tr("Set as default for this scanner"));
    setDefault->setObjectName(u"setDefaultScanProfile"_s);
    ToolbarIcons::set(setDefault, m_profileMenu, "profile-default"_L1);
    auto *clearDefault = menu->addAction(tr("Clear default for this scanner"));
    clearDefault->setObjectName(u"clearDefaultScanProfile"_s);
    connect(setDefault, &QAction::triggered, this, [this] {
        const auto id = m_profilePicker->currentData().toString();
        if (m_profileMenu->isEnabled() && !id.isEmpty()) {
            m_scanners.setDefaultProfile(id);
            updateDefaultProfileIcon();
        }
    });
    connect(clearDefault, &QAction::triggered, this, [this] {
        if (m_profileMenu->isEnabled()) {
            m_scanners.setDefaultProfile({});
            updateDefaultProfileIcon();
        }
    });
    connect(menu, &QMenu::aboutToShow, this, [=, this] {
        const auto id = m_profilePicker->currentData().toString();
        const auto currentDefault = m_scanners.defaultProfile();
        const bool selected = !id.isEmpty();
        create->setEnabled(m_scanners.canScan());
        update->setEnabled(selected && m_scanners.canScan());
        rename->setEnabled(selected);
        duplicate->setEnabled(selected);
        remove->setEnabled(selected);
        setDefault->setEnabled(selected && !m_scanners.selected().isEmpty() && id != currentDefault);
        clearDefault->setEnabled(!currentDefault.isEmpty());
    });
    m_profileMenu->setMenu(menu);
    m_profileMenu->setPopupMode(QToolButton::InstantPopup);
    layout->addWidget(m_profileMenu);

    m_profiles = ScanProfiles::load();
    rebuildProfiles();
    connect(m_profilePicker, &QComboBox::activated, this, &MainWindow::applyProfile);
    return row;
}

void MainWindow::rebuildProfiles(const QString &selected)
{
    m_profilePicker->clear();
    m_profilePicker->addItem(tr("Current settings"));
    for (const auto &profile : std::as_const(m_profiles))
        m_profilePicker->addItem(profile.name, profile.id);
    m_profilePicker->setCurrentIndex(qMax(0, m_profilePicker->findData(selected)));
    updateDefaultProfileIcon();
}

void MainWindow::updateDefaultProfileIcon()
{
    const auto id = m_scanners.defaultProfile();
    const int row = id.isEmpty() ? -1 : m_profilePicker->findData(id);
    const auto icon = row > 0 ? ToolbarIcons::forButton(*m_profileMenu, "profile-default"_L1) : QIcon{};
    for (int i = 1; i < m_profilePicker->count(); ++i) {
        m_profilePicker->setItemIcon(i, i == row ? icon : QIcon{});
        m_profilePicker->setItemData(i, i == row ? tr("Default profile for this scanner") : QString{},
                                    Qt::AccessibleDescriptionRole);
    }
}

void MainWindow::applyStartupProfile()
{
    if (m_startupProfileScanner.isEmpty())
        return;
    if (m_startupProfileScanner != m_scanners.selected() || m_closeApproved) {
        m_startupProfileScanner.clear();
        return;
    }
    // Scanner source restoration also finishes before canScan() becomes true.
    if (!m_scanners.canScan())
        return;
    m_startupProfileScanner.clear();
    const auto id = m_scanners.defaultProfile();
    const int row = id.isEmpty() ? -1 : m_profilePicker->findData(id);
    if (row > 0) {
        m_profilePicker->setCurrentIndex(row);
        startProfile(m_profiles.at(row - 1));
    }
}

void MainWindow::manageProfile(ProfileAction action)
{
    const int index = m_profilePicker->currentIndex() - 1;
    const bool create = action == ProfileAction::Create;
    const bool record = create || action == ProfileAction::Update;
    if ((!create && (index < 0 || index >= m_profiles.size())) || !m_profileMenu->isEnabled()
        || (record && !m_scanners.canScan()))
        return;
    if (record && !m_previewView->selectionCurrent()) {
        QMessageBox::information(this, tr("Scan profile"), tr("Refresh or clear the previous scan area before recording the current settings."));
        return;
    }

    ScanProfile profile = create ? ScanProfile{} : m_profiles.at(index);
    if (action == ProfileAction::Remove) {
        confirm(tr("Delete scan profile?"), tr("Delete the selected scan profile?"), tr("Delete"),
            [this, index, id = profile.id](bool remove) {
                if (remove) {
                    m_scanners.removeDefaultProfile(id);
                    m_profiles.removeAt(index);
                    ScanProfiles::save(m_profiles);
                    rebuildProfiles();
                }
            });
        return;
    }
    const bool duplicate = action == ProfileAction::Duplicate;
    if (create || duplicate || action == ProfileAction::Rename) {
        bool ok = false;
        const auto initial = duplicate ? tr("%1 (copy)").arg(profile.name) : profile.name;
        const auto name = QInputDialog::getText(this, tr("Name scan profile"), tr("Profile name"),
                                               QLineEdit::Normal, initial, &ok).trimmed();
        if (!ok || name.isEmpty())
            return;
        for (const auto &entry : std::as_const(m_profiles)) {
            if ((duplicate || entry.id != profile.id) && entry.name.compare(name, Qt::CaseInsensitive) == 0) {
                QMessageBox::information(this, tr("Scan profile"), tr("A scan profile with this name already exists."));
                return;
            }
        }
        profile.name = name;
    }
    if (record) {
        profile.scannerOptions = ScanProfiles::scannerOptions(m_scanners.snapshot());
        profile.previewResolutions = previewResolutions();
        profile.selection = m_previewView->selection();
        profile.marginEnabled = m_marginEnabled->isChecked();
        profile.margin = m_margin->value();
        profile.output = savePreferences();
        profile.scanPasses = m_scanners.scanPasses();
    }
    if (create || duplicate) {
        profile.id = QUuid::createUuid().toString(QUuid::Id128);
        m_profiles.append(profile);
    } else {
        m_profiles[index] = profile;
    }
    ScanProfiles::save(m_profiles);
    rebuildProfiles(profile.id);
    updateScannerUi();
}

void MainWindow::applyProfile(int index)
{
    if (index <= 0 || index > m_profiles.size() || !m_profilePicker->isEnabled())
        return;
    if (!m_scanners.canScan()) {
        m_actionNotice = tr("Connect a scanner to apply this profile.");
        updateScannerUi();
        return;
    }
    startProfile(m_profiles.at(index - 1));
}

void MainWindow::startProfile(const ScanProfile &profile)
{
    m_pendingProfile = profile;
    m_actionNotice.clear();
    m_scanners.applyProfileOptions(m_pendingProfile->scannerOptions);
}

void MainWindow::finishProfile(const QStringList &unmatched)
{
    if (!m_pendingProfile)
        return;
    const auto profile = std::move(*m_pendingProfile);
    m_pendingProfile.reset();
    if (m_closeApproved)
        return;

    QStringList differences = unmatched;
    const auto &snapshot = m_scanners.snapshot();
    if (!m_scanners.setScanPasses(profile.scanPasses))
        differences.append(tr("Scan passes"));
    auto preview = profile.previewResolutions;
    for (const auto &control : ScanGeometry::resolutionControls(snapshot)) {
        const auto name = control.descriptor.value("name"_L1).toString();
        if (!preview.contains(name))
            continue;
        const auto wanted = preview.take(name);
        const auto actual = (control.writable() ? ScanGeometry::resolutionWord(control, wanted)
                                               : control.value()) / control.scale();
        if (std::abs(wanted - actual) < 1e-8)
            m_previewPreferences.insert(name, wanted);
        else
            preview.insert(name, wanted);
    }
    if (!preview.isEmpty())
        differences.append(tr("Preview resolution"));

    if ((profile.selection.isValid() && (!ScanGeometry::flatbed(snapshot) || m_scanners.areaOptionsUncertain()))
        || !m_previewView->restoreProfileArea(profile.selection)) {
        differences.append(tr("Scan area"));
    }
    if (std::isfinite(profile.margin) && profile.margin >= m_margin->minimum() && profile.margin <= m_margin->maximum()) {
        m_margin->setValue(profile.margin);
        m_marginEnabled->setChecked(profile.marginEnabled);
    } else {
        differences.append(tr("Safety margin"));
    }

    auto output = profile.output;
    if (!QDir::isAbsolutePath(output.folder) || !QFileInfo(output.folder).isDir()) {
        differences.append(tr("Export folder"));
        output.folder = savePreferences().folder;
    }
    setSavePreferences(output);

    differences.removeDuplicates();
    if (differences.isEmpty()) {
        m_actionNotice = tr("Scan profile applied.");
    } else {
        m_actionNotice = tr("Some profile settings differ from the requested values.");
        auto *box = new QMessageBox(QMessageBox::Warning, tr("Scan profile applied with differences"),
            tr("Review these settings before scanning:\n%1").arg(differences.join(u'\n')), QMessageBox::Ok, this);
        box->setTextFormat(Qt::PlainText);
        box->setObjectName(u"scanProfileDifferences"_s);
        box->setAttribute(Qt::WA_DeleteOnClose);
        m_confirmation = box;
        connect(box, &QMessageBox::finished, this, [this] {
            m_confirmation.clear();
            updateScannerUi();
        });
        box->open();
    }
    updateScannerUi();
}

void MainWindow::manageScannerProfile()
{
    const auto page = m_resultView->page();
    if (!page || !m_save->isEnabled())
        return;
    const bool attached = !page->iccProfile().isEmpty();
    QMessageBox dialog(QMessageBox::Information, tr("Scanner ICC profile"),
        (attached ? tr("This scan has an attached ICC profile.") : tr("This scan has no attached ICC profile.")) + u'\n'
        + tr("Assign a profile made for this scanner and scan mode. Assignment labels the existing samples. A color transformation would recalculate their values."),
        QMessageBox::Cancel, this);
    auto *assign = dialog.addButton(tr("Choose profile…"), QMessageBox::AcceptRole);
    auto *remove = attached ? dialog.addButton(tr("Remove profile"), QMessageBox::DestructiveRole) : nullptr;
    dialog.setDefaultButton(QMessageBox::Cancel);
    dialog.exec();
    QByteArray profile;
    if (dialog.clickedButton() == assign) {
        const auto path = QFileDialog::getOpenFileName(this, tr("Choose a scanner ICC profile"), {},
                                                       tr("ICC profiles (*.icc *.icm *.ICC *.ICM)"));
        if (path.isEmpty())
            return;
        QFile file(path);
        if (!QFileInfo(path).isFile() || !file.open(QIODevice::ReadOnly))
            profile.clear();
        else
            profile = file.read(Capture::MaxIccProfileBytes + 1);
        if (profile.isEmpty()) {
            QMessageBox::warning(this, tr("Scanner ICC profile"), tr("The ICC profile could not be read."));
            return;
        }
    } else if (!remove || dialog.clickedButton() != remove) {
        return;
    }
    const bool assigned = !profile.isEmpty();
    if (!m_resultView->assignScannerProfile(std::move(profile))) {
        QMessageBox::warning(this, tr("Scanner ICC profile"),
            tr("Choose a valid scanner input profile that matches the scan's RGB or grayscale samples."));
        return;
    }
    if (m_documentActive)
        m_document->replaceSource(m_resultView->page());
    else
        setResultSaved(false);
    m_actionNotice = assigned ? tr("Scanner ICC profile assigned.") : tr("Scanner ICC profile removed.");
    updateScannerUi();
}

} // namespace NanoScanStudio

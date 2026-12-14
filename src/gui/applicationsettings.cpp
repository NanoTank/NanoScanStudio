// SPDX-License-Identifier: GPL-3.0-or-later
#include "applicationsettings.h"

#include "toolbaricons.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QGroupBox>
#include <QMessageBox>
#include <QPushButton>
#include <QVBoxLayout>

namespace NanoScanStudio {

using namespace Qt::StringLiterals;

ApplicationSettings::ApplicationSettings(QWidget *parent)
    : QDialog(parent), m_installed(ExternalApps::installedApplications())
{
    setObjectName(u"applicationSettingsDialog"_s);
    setWindowTitle(tr("Settings"));
    auto *layout = new QVBoxLayout(this);
    auto *section = new QGroupBox(tr("External applications"), this);
    auto *form = new QFormLayout(section);
    m_target = new QComboBox(section);
    m_target->setObjectName(u"externalTargetPicker"_s);
    m_target->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    m_target->setMinimumContentsLength(22);
    form->addRow(tr("Target application"), m_target);

    auto *actions = new QHBoxLayout;
    auto *browse = new QPushButton(tr("Choose program…"), section);
    browse->setObjectName(u"chooseExternalProgram"_s);
    m_remove = new QPushButton(tr("Remove target"), section);
    m_remove->setObjectName(u"removeExternalTarget"_s);
    actions->addWidget(browse);
    actions->addWidget(m_remove);
    form->addRow(actions);
    layout->addWidget(section);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    buttons->button(QDialogButtonBox::Close)->setText(tr("Close"));
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(buttons);

    showTarget(ExternalApps::configuredTarget());
    connect(m_target, &QComboBox::activated, this, [this](int index) {
        if (index == 0)
            setTarget({});
        else if (index <= m_installed.size())
            setTarget(m_installed.at(index - 1).target);
    });
    connect(m_remove, &QPushButton::clicked, this, [this] { setTarget({}); });
    connect(browse, &QPushButton::clicked, this, [this] {
        const auto path = QFileDialog::getOpenFileName(this, tr("Choose a program"));
        if (path.isEmpty())
            return;
        const ExternalApps::Target target{ExternalApps::Kind::Program, path};
        if (ExternalApps::application(target))
            setTarget(target);
        else
            QMessageBox::warning(this, tr("Program unavailable"), tr("Choose an executable program file."));
    });
}

void ApplicationSettings::setTarget(const ExternalApps::Target &target)
{
    ExternalApps::setConfiguredTarget(target);
    showTarget(target);
    emit targetChanged();
}

void ApplicationSettings::showTarget(const ExternalApps::Target &target)
{
    m_target->clear();
    m_target->addItem(tr("No target application"));
    const auto fallback = ToolbarIcons::forButton(*m_remove, "open-external"_L1);
    int current = 0;
    for (const auto &application : std::as_const(m_installed)) {
        m_target->addItem(application.icon.isNull() ? fallback : application.icon, application.name);
        if (application.target == target)
            current = m_target->count() - 1;
    }
    const bool configured = target.kind != ExternalApps::Kind::None;
    if (configured && current == 0) {
        const auto application = ExternalApps::application(target);
        m_target->addItem(fallback, application ? application->name : tr("Target application unavailable"));
        current = m_target->count() - 1;
    }
    m_target->setCurrentIndex(current);
    m_remove->setEnabled(configured);
}

} // namespace NanoScanStudio

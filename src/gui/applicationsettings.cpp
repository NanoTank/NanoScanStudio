// SPDX-License-Identifier: GPL-3.0-or-later
#include "applicationsettings.h"

#include "scangeometry.h"
#include "toolbaricons.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QGroupBox>
#include <QJsonArray>
#include <QMessageBox>
#include <QPushButton>
#include <QSignalBlocker>
#include <QVBoxLayout>

#include <algorithm>
#include <limits>

namespace NanoScanStudio {

using namespace Qt::StringLiterals;

ApplicationSettings::ApplicationSettings(const QJsonObject &scannerOptions,
                                         const QHash<QString, double> &previewPreferences, QWidget *parent)
    : QDialog(parent), m_installed(ExternalApps::installedApplications())
{
    setObjectName(u"applicationSettingsDialog"_s);
    setWindowTitle(tr("Settings"));
    auto *layout = new QVBoxLayout(this);
    auto *preview = new QGroupBox(tr("Scan preview"), this);
    preview->setObjectName(u"scanPreviewSettings"_s);
    auto *previewForm = new QFormLayout(preview);
    const auto addResolution = [&](const QString &name, const QString &label, QWidget *field) {
        field->setObjectName(u"preview-"_s + name);
        field->setToolTip(tr("Resolution for the preview scan."));
        previewForm->addRow(label, field);
    };
    for (const auto &control : ScanGeometry::resolutionControls(scannerOptions)) {
        if (!control.writable())
            continue;
        const auto &descriptor = control.descriptor;
        const auto name = descriptor.value("name"_L1).toString();
        const auto label = name == "x-resolution"_L1 ? tr("Preview horizontal DPI")
            : name == "y-resolution"_L1 ? tr("Preview vertical DPI") : tr("Preview resolution");
        const auto constraint = descriptor.value("constraint"_L1).toObject();
        const auto target = ScanGeometry::resolutionWord(control, previewPreferences.value(name, 100));
        if (target <= 0)
            continue;
        if (constraint.value("kind"_L1).toString() == "words"_L1) {
            auto *choice = new QComboBox(preview);
            QList<qint64> values;
            for (const auto &entry : constraint.value("values"_L1).toArray())
                if (entry.toInteger() > 0)
                    values.append(entry.toInteger());
            std::ranges::sort(values);
            for (const auto value : values) {
                if (choice->findData(value) < 0)
                    choice->addItem(tr("%L1 dpi").arg(value / control.scale()), value);
            }
            choice->setCurrentIndex(choice->findData(target));
            connect(choice, &QComboBox::activated, this, [this, choice, name, scale = control.scale()](int index) {
                emit previewResolutionChanged(name, choice->itemData(index).toLongLong() / scale);
            });
            addResolution(name, label, choice);
        } else {
            auto *spin = new QDoubleSpinBox(preview);
            const auto [low, high] = control.limits().value_or(
                std::pair<qint64, qint64>{1, std::numeric_limits<qint32>::max()});
            spin->setDecimals(control.scale() == 1 ? 0 : 5);
            spin->setRange(std::max<qint64>(1, low) / control.scale(), high / control.scale());
            spin->setSingleStep(std::max<qint64>(1, constraint.value("quant"_L1).toInteger()) / control.scale());
            spin->setSuffix(tr(" dpi"));
            spin->setKeyboardTracking(false);
            spin->setValue(target / control.scale());
            connect(spin, &QDoubleSpinBox::editingFinished, this, [this, spin, name, control,
                                                                 previous = target / control.scale()]() mutable {
                const auto accepted = ScanGeometry::resolutionWord(control, spin->value()) / control.scale();
                if (spin->value() != accepted) {
                    const QSignalBlocker block(spin);
                    spin->setValue(accepted);
                }
                if (previous != accepted) {
                    previous = accepted;
                    emit previewResolutionChanged(name, accepted);
                }
            });
            addResolution(name, label, spin);
        }
    }
    if (!previewForm->rowCount()) {
        const auto name = u"resolution"_s;
        auto *spin = new QDoubleSpinBox(preview);
        spin->setRange(1, std::numeric_limits<qint32>::max());
        spin->setSuffix(tr(" dpi"));
        spin->setKeyboardTracking(false);
        spin->setValue(previewPreferences.value(name, 100));
        connect(spin, &QDoubleSpinBox::valueChanged, this, [this, name](double dpi) {
            emit previewResolutionChanged(name, dpi);
        });
        addResolution(name, tr("Preview resolution"), spin);
    }
    layout->addWidget(preview);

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
    browse->setAutoDefault(false);
    m_remove = new QPushButton(tr("Remove target"), section);
    m_remove->setObjectName(u"removeExternalTarget"_s);
    m_remove->setAutoDefault(false);
    actions->addWidget(browse);
    actions->addWidget(m_remove);
    form->addRow(actions);
    layout->addWidget(section);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    auto *close = buttons->button(QDialogButtonBox::Close);
    close->setText(tr("Close"));
    close->setAutoDefault(false);
    close->setDefault(false);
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

// SPDX-License-Identifier: GPL-3.0-or-later
#include "mainwindow.h"

#include "applicationsettings.h"
#include "documentpages.h"
#include "scanview.h"
#include "savedialog.h"
#include "toolbaricons.h"
#include "scangeometry.h"
#include "scannerdialog.h"
#include "scanneroptions.h"

#include <QApplication>
#include <QCheckBox>
#include <QCloseEvent>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QJsonArray>
#include <QFrame>
#include <QFutureWatcher>
#include <QLabel>
#include <QMessageBox>
#include <QProgressBar>
#include <QPushButton>
#include <QScreen>
#include <QScrollArea>
#include <QSettings>
#include <QShortcut>
#include <QSignalBlocker>
#include <QSplitter>
#include <QStyleOptionFocusRect>
#include <QStylePainter>
#include <QTabWidget>
#include <QThreadPool>
#include <QTimer>
#include <QToolButton>

#include <algorithm>
#include <limits>

namespace NanoScanStudio {
namespace {

using namespace Qt::StringLiterals;

class KeyboardSplitterHandle final : public QSplitterHandle
{
public:
    explicit KeyboardSplitterHandle(QSplitter *splitter)
        : QSplitterHandle(splitter->orientation(), splitter)
    {
        setFocusPolicy(Qt::StrongFocus);
        setAttribute(Qt::WA_Hover);
    }

protected:
    void keyPressEvent(QKeyEvent *event) override
    {
        if (event->key() != Qt::Key_Left && event->key() != Qt::Key_Right) {
            QSplitterHandle::keyPressEvent(event);
            return;
        }

        // QSplitterHandle takes a position measured from the left in both layouts.
        const int step = fontMetrics().height();
        moveSplitter(x() + (event->key() == Qt::Key_Left ? -step : step));
        event->accept();
    }

    void paintEvent(QPaintEvent *event) override
    {
        QSplitterHandle::paintEvent(event);
        if (hasFocus()) {
            QStylePainter painter(this);
            QStyleOptionFocusRect focus;
            focus.initFrom(this);
            focus.backgroundColor = palette().color(QPalette::Window);
            painter.drawPrimitive(QStyle::PE_FrameFocusRect, focus);
        }
    }
};

class WorkspaceSplitter final : public QSplitter
{
public:
    using QSplitter::QSplitter;

protected:
    QSplitterHandle *createHandle() override { return new KeyboardSplitterHandle(this); }
};

class ScanStatusLabel final : public QLabel
{
public:
    using QLabel::QLabel;

    QSize sizeHint() const override
    {
        return {fontMetrics().horizontalAdvance(text()), fontMetrics().height()};
    }
};

class ScanActionBar final : public QWidget
{
public:
    ScanActionBar(QWidget *capture, QWidget *activity, QWidget *result, QWidget *parent)
        : QWidget(parent)
        , m_capture(capture)
        , m_activity(activity)
        , m_result(result)
        , m_grid(new QGridLayout(this))
    {
        setObjectName(u"scanActionBar"_s);
        m_grid->setContentsMargins(0, 0, 0, 0);
        m_grid->setColumnStretch(1, 1);
        m_grid->addWidget(m_capture, 0, 0);
        m_grid->addWidget(m_result, 0, 2);

        // The middle group can move below the buttons before its preferred
        // width constrains the window. Both sets of buttons keep their widths.
        m_activity->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        m_grid->addWidget(m_activity, 0, 1);
    }

protected:
    bool event(QEvent *event) override
    {
        const bool handled = QWidget::event(event);
        if (event->type() == QEvent::LayoutRequest)
            updateLayout();
        return handled;
    }

    void resizeEvent(QResizeEvent *event) override
    {
        QWidget::resizeEvent(event);
        updateLayout();
    }

    void changeEvent(QEvent *event) override
    {
        QWidget::changeEvent(event);
        if (event->type() == QEvent::FontChange || event->type() == QEvent::StyleChange)
            updateLayout();
    }

private:
    void updateLayout()
    {
        const int inlineWidth = m_capture->sizeHint().width() + m_activity->sizeHint().width()
            + m_result->sizeHint().width() + 2 * qMax(0, m_grid->horizontalSpacing());
        const bool stacked = width() < inlineWidth;
        if (m_stacked == stacked)
            return;
        m_stacked = stacked;
        m_grid->removeWidget(m_activity);
        if (m_stacked)
            m_grid->addWidget(m_activity, 1, 0, 1, 3);
        else
            m_grid->addWidget(m_activity, 0, 1);
    }

    QWidget *m_capture;
    QWidget *m_activity;
    QWidget *m_result;
    QGridLayout *m_grid;
    bool m_stacked = false;
};

QLabel *sectionTitle(const QString &text, QWidget *parent)
{
    auto *title = new QLabel(text, parent);
    auto font = title->font();
    font.setBold(true);
    title->setFont(font);
    return title;
}

QFrame *separator(QWidget *parent)
{
    auto *line = new QFrame(parent);
    line->setFrameShape(QFrame::HLine);
    line->setFrameShadow(QFrame::Sunken);
    return line;
}

QComboBox *unavailableChoice(const QString &placeholder, const QString &tooltip, QWidget *parent)
{
    auto *choice = new QComboBox(parent);
    choice->setPlaceholderText(placeholder);
    choice->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    choice->setMinimumContentsLength(8);
    choice->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    choice->setToolTip(tooltip);
    choice->setEnabled(false);
    return choice;
}

QPushButton *unavailableButton(const QString &name, QLatin1StringView icon, const QString &tooltip, QWidget *parent)
{
    auto *button = new QPushButton(name, parent);
    if (!icon.isEmpty())
        ToolbarIcons::set(button, icon);
    button->setToolTip(tooltip);
    button->setEnabled(false);
    return button;
}

QPushButton *scanButton(const QString &name, QLatin1StringView icon, const QString &tooltip, QWidget *parent)
{
    auto *button = unavailableButton(name, icon, tooltip, parent);
    const int iconSize = button->style()->pixelMetric(QStyle::PM_ToolBarIconSize, nullptr, button);
    button->setIconSize({iconSize, iconSize});
    button->setMinimumHeight(qMax(button->sizeHint().height(), 2 * button->fontMetrics().height()));
    return button;
}

QFormLayout *settingsForm(QVBoxLayout *column)
{
    auto *form = new QFormLayout;
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    form->setRowWrapPolicy(QFormLayout::WrapLongRows);
    form->setLabelAlignment(Qt::AlignLeading | Qt::AlignVCenter);
    column->addLayout(form);
    return form;
}

} // namespace

MainWindow::MainWindow(QWidget *parent, ScannerController::Options options)
    : QMainWindow(parent), m_scanners(std::move(options))
{
    setWindowTitle(QApplication::applicationDisplayName());

    auto *central = new QWidget(this);
    auto *layout = new QVBoxLayout(central);
    layout->addWidget(createDeviceBar());
    layout->addWidget(separator(central));

    m_workspace = new WorkspaceSplitter(Qt::Horizontal, central);
    m_workspace->setObjectName(u"workspace"_s);
    m_workspace->setChildrenCollapsible(false);
    m_workspace->addWidget(createSettingsPanel());
    m_views = new QTabWidget(m_workspace);
    m_views->setObjectName(u"scanViews"_s);
    m_views->setDocumentMode(true);
    m_previewView = new ScanView(ScanView::Kind::Preview, m_views);
    m_views->addTab(m_previewView, tr("Scan preview"));
    m_resultView = new ScanView(ScanView::Kind::Result, m_views);
    connect(m_resultView, &ScanView::scannerProfileRequested, this, &MainWindow::manageScannerProfile);
    m_document = new DocumentPages(m_resultView);
    m_resultView->addDocumentPanel(m_document);
    m_document->hide();
    connect(m_resultView, &ScanView::documentPanelToggled, this, &MainWindow::toggleDocument);
    connect(m_document, &DocumentPages::selectionChanged, this, &MainWindow::showDocumentPage);
    connect(m_document, &DocumentPages::documentChanged, this, [this] {
        setResultSaved(false);
        updateScannerUi();
    });
    connect(m_document, &DocumentPages::removeRequested, this, &MainWindow::removeDocumentPage);
    m_views->addTab(m_resultView, tr("Scan result"));
    m_workspace->addWidget(m_views);
    m_workspace->setStretchFactor(0, 0);
    m_workspace->setStretchFactor(1, 1);
    auto *divider = m_workspace->handle(1);
    divider->setAccessibleName(tr("Settings and image views divider"));
    divider->setToolTip(tr("Drag the divider or use the Left and Right keys to resize the panes."));
    layout->addWidget(m_workspace, 1);
    layout->addWidget(separator(central));
    layout->addWidget(createScanBar());
    setCentralWidget(central);

    auto *closeShortcut = new QShortcut(QKeySequence::Close, this);
    connect(closeShortcut, &QShortcut::activated, this, &QWidget::close);

    QSettings settings;
    settings.beginGroup(u"MainWindow"_s);
    const QSize defaultSize(1160, 760);
    if (!restoreGeometry(settings.value(u"geometry"_s).toByteArray())) {
        const auto *display = screen();
        resize(display ? defaultSize.boundedTo(display->availableGeometry().size() * 0.9) : defaultSize);
    }
    const int settingsWidth = 19 * fontMetrics().height();
    if (!m_workspace->restoreState(settings.value(u"splitter"_s).toByteArray()))
        m_workspace->setSizes({settingsWidth, qMax(0, width() - settingsWidth)});
    m_advanced->setChecked(settings.value(u"advancedExpanded"_s, false).toBool());

    connect(&m_scanners, &ScannerSession::devicesChanged, this, &MainWindow::rebuildPicker);
    connect(&m_scanners, &ScannerSession::changed, this, &MainWindow::updateScannerUi);
    connect(&m_scanners, &ScannerSession::changed, this, &MainWindow::applyStartupProfile);
    connect(&m_scanners, &ScannerSession::optionsChanged, this, &MainWindow::updateAreaContext);
    connect(&m_scanners, &ScannerSession::profileOptionsApplied, this, &MainWindow::finishProfile);
    connect(&m_scanners, &ScannerSession::geometryChanged, this, [this] {
        m_previewView->setAreaContext(ScanGeometry::bounds(m_scanners.snapshot()), true);
        updateScannerUi();
    });
    connect(m_previewView, &ScanView::areaChanged, this, &MainWindow::updateScannerUi);
    const auto applyMargin = [this] {
        const bool enabled = m_marginEnabled->isChecked();
        m_margin->setEnabled(enabled);
        m_previewView->setSafetyMargin(enabled ? m_margin->value() : 0);
        QSettings settings;
        settings.setValue(u"ScanArea/marginEnabled"_s, enabled);
        settings.setValue(u"ScanArea/marginMm"_s, m_margin->value());
    };
    settings.endGroup();
    m_marginEnabled->setChecked(settings.value(u"ScanArea/marginEnabled"_s, true).toBool());
    m_margin->setValue(settings.value(u"ScanArea/marginMm"_s, 1).toDouble());
    applyMargin();
    connect(m_marginEnabled, &QCheckBox::toggled, this, applyMargin);
    connect(m_margin, &QDoubleSpinBox::valueChanged, this, applyMargin);
    connect(&m_scanners, &ScannerSession::previewReady, this, [this](const auto &page, bool restored) {
        if (!m_closeApproved) {
            m_previewView->setPage(page, !restored);
            m_views->setCurrentWidget(m_previewView);
            updateScannerUi();
        }
    });
    connect(&m_scanners, &ScannerSession::coverageConfirmationRequested, this, [this] {
        confirm(tr("Use a larger scan area?"),
                tr("The scanner could only cover the selection with a larger area. Scan the larger area?"),
                tr("Scan larger area"), [this](bool accepted) { m_scanners.acceptCoverage(accepted); });
    });
    connect(&m_scanners, &ScannerSession::settled, this, &QWidget::close, Qt::QueuedConnection);
    connect(&m_scanners, &ScannerSession::pageReady, this, [this](const auto &page) {
        m_candidate = page;
        offerResult();
    });
    m_exportProgress = new QTimer(this);
    m_exportProgress->setInterval(50);
    connect(m_exportProgress, &QTimer::timeout, this, [this] {
        m_progress->setValue(m_exportStatus->progress.load(std::memory_order_relaxed));
    });
    refreshExternalTarget();
    QThreadPool::globalInstance()->start(ExternalApps::cleanOldHandoffs);
    rebuildPicker();
    updateScannerUi();
}

MainWindow::~MainWindow()
{
    if (m_exportStatus)
        m_exportStatus->cancelled.store(true, std::memory_order_relaxed);
}

void MainWindow::showEvent(QShowEvent *event)
{
    QMainWindow::showEvent(event);
    if (std::exchange(m_firstShow, false)) {
        if (!m_scanners.defaultProfile().isEmpty())
            m_startupProfileScanner = m_scanners.selected();
        QTimer::singleShot(0, &m_scanners, &ScannerSession::restoreConnection);
    }
}

void MainWindow::changeEvent(QEvent *event)
{
    QMainWindow::changeEvent(event);
    if (m_exportProgress && (event->type() == QEvent::PaletteChange || event->type() == QEvent::ThemeChange
                            || event->type() == QEvent::ActivationChange)) {
        refreshExternalTarget();
        updateDefaultProfileIcon();
        updateScannerUi();
    }
}

QWidget *MainWindow::createDeviceBar()
{
    auto *bar = new QWidget(this);
    auto *row = new QHBoxLayout(bar);
    row->setContentsMargins(0, 0, 0, 0);

    auto *label = new QLabel(tr("&Scanner"), bar);
    m_picker = unavailableChoice(tr("No scanner selected"), tr("Select a known scanner. Use Manage scanners to add one."), bar);
    m_picker->setObjectName(u"scannerPicker"_s);
    m_picker->setMinimumContentsLength(19);
    m_picker->setMaximumWidth(500);
    m_picker->setAccessibleName(tr("Scanner"));
    label->setBuddy(m_picker);
    connect(m_picker, &QComboBox::activated, this, [this](int index) {
        m_scanners.select(m_picker->itemData(index).toString());
    });

    m_connection = new QLabel(bar);
    m_connection->setObjectName(u"connectionStatus"_s);

    row->addWidget(label);
    row->addWidget(m_picker, 2);
    row->addWidget(m_connection);
    row->addStretch(3);
    auto *manage = new QPushButton(tr("Manage scanners"), bar);
    ToolbarIcons::set(manage, "scanner"_L1);
    manage->setObjectName(u"manageScanners"_s);
    manage->setToolTip(tr("Search for scanners and manage known devices."));
    connect(manage, &QPushButton::clicked, this, &MainWindow::manageScanners);
    row->addWidget(manage);
    auto *settings = new QPushButton(tr("Settings"), bar);
    ToolbarIcons::set(settings, "settings"_L1);
    settings->setObjectName(u"applicationSettings"_s);
    settings->setToolTip(tr("Configure application preferences."));
    connect(settings, &QPushButton::clicked, this, &MainWindow::openApplicationSettings);
    row->addWidget(settings);
    return bar;
}

QWidget *MainWindow::createSettingsPanel()
{
    auto *scroll = new QScrollArea(m_workspace);
    scroll->setObjectName(u"settingsPane"_s);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

    auto *panel = new QWidget;
    auto *layout = new QVBoxLayout(panel);
    layout->setContentsMargins(2, 0, layout->spacing(), 0);
    layout->addWidget(sectionTitle(tr("Scan settings"), panel));

    const auto placeholder = u"—"_s;

    auto *form = settingsForm(layout);
    form->addRow(tr("Scan profile"), createProfileRow(panel));

    layout->addWidget(separator(panel));
    m_advanced = new QToolButton(panel);
    m_advanced->setObjectName(u"advancedSettings"_s);
    m_advanced->setText(tr("&Advanced scanner settings"));
    m_advanced->setToolTip(tr("Show or hide advanced scanner settings."));
    m_advanced->setCheckable(true);
    m_advanced->setAutoRaise(true);
    m_advanced->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_advanced->setArrowType(Qt::RightArrow);
    layout->addWidget(m_advanced, 0, Qt::AlignLeading);

    auto *details = new QWidget(panel);
    details->setObjectName(u"advancedDetails"_s);
    details->hide();
    layout->addWidget(details);
    auto *options = new ScannerOptions(m_scanners, form, details, this);
    form->addRow(tr("Paper size"), unavailableChoice(placeholder, tr("Paper size selection is unavailable in this version."), panel));
    m_previewSettings = settingsForm(layout);
    m_marginEnabled = new QCheckBox(tr("Safety margin"), panel);
    m_marginEnabled->setObjectName(u"marginEnabled"_s);
    m_marginEnabled->setToolTip(tr("Include a safety margin on all four sides of the selected area."));
    m_margin = new QDoubleSpinBox(panel);
    m_margin->setObjectName(u"safetyMargin"_s);
    m_margin->setAccessibleName(tr("Safety margin per side"));
    m_margin->setDecimals(2);
    m_margin->setRange(0, 1000);
    m_margin->setSingleStep(0.1);
    m_margin->setSuffix(tr(" mm"));
    m_margin->setKeyboardTracking(false);
    m_previewSettings->addRow(m_marginEnabled, m_margin);
    connect(m_advanced, &QToolButton::toggled, options, &ScannerOptions::setAdvancedVisible);
    connect(m_advanced, &QToolButton::toggled, this, [this](bool expanded) {
        m_advanced->setArrowType(expanded ? Qt::DownArrow : Qt::RightArrow);
    });

    layout->addStretch();
    scroll->setWidget(panel);
    const int scrollbar = style()->pixelMetric(QStyle::PM_ScrollBarExtent);
    scroll->setMinimumWidth(m_advanced->sizeHint().width() + layout->contentsMargins().left()
                            + layout->contentsMargins().right() + scrollbar);
    return scroll;
}

QWidget *MainWindow::createScanBar()
{
    auto *capture = new QWidget;
    auto *captureRow = new QHBoxLayout(capture);
    captureRow->setContentsMargins(0, 0, 0, 0);
    m_preview = scanButton(tr("Preview"), "preview"_L1, tr("Scan the full flatbed for the preview."), capture);
    m_preview->setObjectName(u"startPreview"_s);
    captureRow->addWidget(m_preview);
    connect(m_preview, &QPushButton::clicked, this, [this] {
        m_actionNotice.clear();
        m_scanners.preview(previewResolutions());
    });
    m_scan = scanButton(tr("Scan"), "scan"_L1, tr("Acquire a scan with the current settings."), capture);
    m_scan->setObjectName(u"startScan"_s);
    captureRow->addWidget(m_scan);
    connect(m_scan, &QPushButton::clicked, this, [this] {
        m_actionNotice.clear();
        if (m_previewView->hasUnmappedPreview()) {
            confirm(tr("Scan the whole flatbed?"),
                    tr("Physical selection is unavailable. Scanning the whole flatbed at the main resolution may take longer and produce much more data."),
                    tr("Scan whole flatbed"), [this](bool accepted) {
                        if (accepted)
                            m_scanners.scanFullFlatbed();
                    });
        } else if (m_previewView->selectionCurrent()) {
            m_scanners.scan(m_previewView->selection(), m_marginEnabled->isChecked() ? m_margin->value() : 0);
        }
    });
    m_cancel = scanButton(tr("Cancel"), "cancel"_L1, tr("Cancel the active scan."), capture);
    m_cancel->setObjectName(u"cancelScan"_s);
    captureRow->addWidget(m_cancel);
    connect(m_cancel, &QPushButton::clicked, this, [this] {
        if (m_exportStatus) {
            m_exportStatus->cancelled.store(true, std::memory_order_relaxed);
            updateScannerUi();
        } else {
            m_scanners.cancel();
        }
    });

    auto *activity = new QWidget;
    auto *activityRow = new QHBoxLayout(activity);
    activityRow->setContentsMargins(0, 0, 0, 0);
    m_scanStatus = new ScanStatusLabel(activity);
    m_scanStatus->setObjectName(u"scanStatus"_s);
    m_scanStatus->setWordWrap(true);
    m_scanStatus->setTextFormat(Qt::PlainText);
    m_progress = new QProgressBar(activity);
    m_progress->setObjectName(u"scanProgress"_s);
    m_progress->setAccessibleName(tr("Scan progress"));
    m_progress->setMinimumWidth(12 * m_scanStatus->fontMetrics().height());
    m_progress->setMinimumHeight(qMax(m_progress->sizeHint().height(), m_scanStatus->fontMetrics().height()));
    activityRow->addWidget(m_scanStatus);
    activityRow->addWidget(m_progress, 1);

    auto *result = new QWidget;
    auto *resultRow = new QHBoxLayout(result);
    resultRow->setContentsMargins(0, 0, 0, 0);
    m_discard = scanButton(tr("Discard"), "discard"_L1, tr("Discard the current scan result."), result);
    m_discard->setObjectName(u"discardResult"_s);
    resultRow->addWidget(m_discard);
    connect(m_discard, &QPushButton::clicked, this, &MainWindow::discardResult);
    m_open = scanButton(tr("Open in"), {}, {}, result);
    m_open->setObjectName(u"openExternal"_s);
    m_open->setLayoutDirection(Qt::RightToLeft);
    resultRow->addWidget(m_open);
    connect(m_open, &QPushButton::clicked, this, &MainWindow::openResult);
    m_save = scanButton(tr("Save…"), "save"_L1, tr("Save the current scan result."), result);
    m_save->setObjectName(u"saveResult"_s);
    resultRow->addWidget(m_save);
    connect(m_save, &QPushButton::clicked, this, &MainWindow::saveResult);
    return new ScanActionBar(capture, activity, result, this);
}

void MainWindow::rebuildPicker()
{
    const QSignalBlocker blocker(m_picker);
    m_picker->clear();
    for (const auto &device : m_scanners.known())
        m_picker->addItem(device.name, device.id);
    m_picker->setCurrentIndex(m_picker->findData(m_scanners.selected()));
    updateDefaultProfileIcon();
    updateScannerUi();
}

void MainWindow::updateScannerUi()
{
    m_picker->setEnabled(m_scanners.available() && !m_scanners.known().isEmpty());
    m_connection->setText(m_scanners.connectionText());
    const bool canStart = !m_confirmation && !m_saveDialog && !m_export && !m_launch && !m_closeApproved && !m_pendingProfile;
    const bool canScan = m_scanners.canScan() && canStart;
    const bool canManageProfiles = canStart && !m_scanners.isCapturing()
        && (m_startupProfileScanner.isEmpty() || m_scanners.available());
    m_profilePicker->setEnabled(canManageProfiles && !m_profiles.isEmpty());
    m_profileMenu->setEnabled(canManageProfiles && (canScan || !m_profiles.isEmpty()));
    const bool selectedArea = m_previewView->selection().isValid();
    const bool physicalBlocked = selectedArea && m_scanners.areaOptionsUncertain();
    const bool wholeFlatbed = m_previewView->hasUnmappedPreview();
    m_scan->setEnabled(canScan && (wholeFlatbed ? m_scanners.canPreview()
                                               : m_previewView->selectionCurrent() && !physicalBlocked));
    m_scan->setToolTip(wholeFlatbed ? tr("Scan the whole flatbed at the main resolution.")
        : physicalBlocked ? tr("Reconnect or make a new preview before scanning the selection.")
        : m_documentActive ? tr("Scan and add a page to the PDF document.") : tr("Acquire a scan with the current settings."));
    m_preview->setEnabled(m_scanners.canPreview() && canStart);
    m_preview->setToolTip(m_scanners.canScan() && !m_scanners.canPreview()
        ? tr("Preview requires a flatbed source with a readable full scan area.")
        : tr("Scan the full flatbed for the preview."));
    for (auto *field : std::as_const(m_previewFields))
        field->setEnabled(m_scanners.canPreview() && !m_confirmation);
    const bool canChangeMargin = !m_scanners.isCapturing() && !m_confirmation && !m_closeApproved && !m_pendingProfile;
    m_marginEnabled->setEnabled(canChangeMargin);
    m_margin->setEnabled(canChangeMargin && m_marginEnabled->isChecked());
    m_previewView->setAreaEditable(canScan && !m_scanners.areaOptionsUncertain(), canScan);
    const bool exporting = m_export != nullptr;
    const bool cancelling = exporting && m_exportStatus->cancelled.load(std::memory_order_relaxed);
    m_cancel->setEnabled(exporting ? !cancelling : m_scanners.canCancel());
    m_cancel->setToolTip(exporting ? tr("Cancel the active export.") : tr("Cancel the active scan."));
    const bool canEditResult = !m_scanners.isCapturing() && canStart;
    const bool canUseResult = m_resultView->page() && canEditResult;
    m_document->setEnabled(canEditResult);
    m_resultView->setDocumentPanelEnabled(canEditResult);
    m_resultView->setProfileEditable(canUseResult);
    m_open->setEnabled(canUseResult && !m_documentActive && m_externalApp.has_value());
    if (m_documentActive)
        m_open->setToolTip(tr("Save the document as PDF to open it in another application."));
    else if (m_handoff)
        m_open->setToolTip(tr("Opening the scan in the target application…"));
    else if (m_externalTarget.kind == ExternalApps::Kind::None)
        m_open->setToolTip(tr("Set a target application in Settings."));
    else if (!m_externalApp)
        m_open->setToolTip(tr("The target application is unavailable. Check the selection in Settings."));
    else if (!m_resultView->page())
        m_open->setToolTip(tr("There is no scan result yet."));
    else
        m_open->setToolTip(tr("Open the scan result in %1.").arg(m_externalApp->name));
    m_save->setEnabled(canUseResult);
    m_discard->setEnabled(canEditResult && (m_documentActive || m_resultView->page()));
    m_discard->setToolTip(m_documentActive ? tr("Close the current PDF document.") : tr("Discard the current scan result."));
    m_progress->setAccessibleName(exporting || m_launch ? tr("Export progress") : tr("Scan progress"));
    const bool running = m_scanners.isCapturing();
    const auto scanProgress = m_scanners.progress();
    const bool determinate = running && scanProgress && scanProgress->total;
    auto status = running || m_actionNotice.isEmpty() ? m_scanners.status() : m_actionNotice;
    if (exporting)
        status = cancelling ? tr("Cancelling export…") : m_handoff ? tr("Preparing scan for external application…") : tr("Saving scan…");
    else if (m_launch)
        status = tr("Opening scan in %1…").arg(m_handoff->app.name);
    m_scanStatus->setText(status);
    m_scanStatus->setToolTip(status);
    m_progress->setEnabled(running || exporting || m_launch);
    m_progress->setTextVisible(determinate || exporting);
    m_progress->setRange(0, m_launch || (running && !determinate && !exporting) ? 0 : 1000);
    m_progress->setValue(exporting ? m_exportStatus->progress.load(std::memory_order_relaxed)
        : determinate ? int(scanProgress->bytes * 1000 / *scanProgress->total) : 0);
}

void MainWindow::updateAreaContext()
{
    const auto &snapshot = m_scanners.snapshot();
    const auto session = m_scanners.sessionId();
    const auto device = m_scanners.selected();
    const bool deviceChanged = m_previewDevice != device;
    const bool changed = deviceChanged || m_areaSession != session || !ScanGeometry::sameCoordinateContext(m_areaContext, snapshot);
    if (deviceChanged)
        m_previewPreferences.clear();
    m_previewDevice = device;
    m_areaSession = session;
    m_areaContext = snapshot;
    m_previewView->setAreaContext(ScanGeometry::bounds(snapshot), changed);
    rebuildPreviewResolutions();
    updateScannerUi();
}

void MainWindow::rebuildPreviewResolutions()
{
    for (auto *field : std::as_const(m_previewFields))
        m_previewSettings->removeRow(field);
    m_previewFields.clear();

    for (const auto &control : ScanGeometry::resolutionControls(m_scanners.snapshot())) {
        if (!control.writable())
            continue;
        const auto &descriptor = control.descriptor;
        const auto name = descriptor.value("name"_L1).toString();
        const auto label = name == "x-resolution"_L1 ? tr("Preview horizontal DPI")
            : name == "y-resolution"_L1 ? tr("Preview vertical DPI") : tr("Preview resolution");
        const auto constraint = descriptor.value("constraint"_L1).toObject();
        const auto target = ScanGeometry::resolutionWord(control, m_previewPreferences.value(name, 100));
        if (target <= 0)
            continue;
        QWidget *field = nullptr;
        if (constraint.value("kind"_L1).toString() == "words"_L1) {
            auto *choice = new QComboBox;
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
                m_previewPreferences.insert(name, choice->itemData(index).toLongLong() / scale);
            });
            field = choice;
        } else {
            auto *spin = new QDoubleSpinBox;
            const auto [low, high] = control.limits().value_or(
                std::pair<qint64, qint64>{1, std::numeric_limits<qint32>::max()});
            spin->setDecimals(control.scale() == 1 ? 0 : 5);
            spin->setRange(std::max<qint64>(1, low) / control.scale(), high / control.scale());
            spin->setSingleStep(std::max<qint64>(1, constraint.value("quant"_L1).toInteger()) / control.scale());
            spin->setSuffix(tr(" dpi"));
            spin->setKeyboardTracking(false);
            spin->setValue(target / control.scale());
            connect(spin, &QDoubleSpinBox::editingFinished, this, [this, spin, name, control] {
                const auto accepted = ScanGeometry::resolutionWord(control, spin->value()) / control.scale();
                m_previewPreferences.insert(name, accepted);
                spin->setValue(accepted);
            });
            field = spin;
        }
        field->setObjectName(u"preview-"_s + name);
        field->setToolTip(tr("Resolution for the preview scan."));
        m_previewSettings->insertRow(m_previewFields.size(), label, field);
        m_previewFields.insert(name, field);
    }
}

QHash<QString, double> MainWindow::previewResolutions() const
{
    QHash<QString, double> result;
    for (const auto &control : ScanGeometry::resolutionControls(m_scanners.snapshot())) {
        const auto name = control.descriptor.value("name"_L1).toString();
        const auto *field = m_previewFields.value(name);
        if (const auto *choice = qobject_cast<const QComboBox *>(field))
            result.insert(name, choice->currentData().toLongLong() / control.scale());
        else if (const auto *spin = qobject_cast<const QDoubleSpinBox *>(field))
            result.insert(name, ScanGeometry::resolutionWord(control, spin->value()) / control.scale());
    }
    return result;
}

void MainWindow::manageScanners()
{
    if (m_closeApproved)
        return;
    if (!m_scannerDialog) {
        m_scannerDialog = new ScannerDialog(m_scanners, this);
        m_scannerDialog->open();
    } else {
        m_scannerDialog->raise();
        m_scannerDialog->activateWindow();
    }
}

void MainWindow::confirm(const QString &title, const QString &question, const QString &action,
                         std::function<void(bool)> done)
{
    auto *box = new QMessageBox(QMessageBox::Warning, title, question, QMessageBox::Cancel, this);
    box->setAttribute(Qt::WA_DeleteOnClose);
    auto *accept = box->addButton(action, QMessageBox::DestructiveRole);
    box->setDefaultButton(QMessageBox::Cancel);
    m_confirmation = box;
    connect(box, &QMessageBox::finished, this, [this, box, accept, done = std::move(done)] {
        m_confirmation.clear();
        done(box->clickedButton() == accept);
        updateScannerUi();
    });
    box->open();
    updateScannerUi();
}

void MainWindow::offerResult()
{
    if (!m_candidate || m_confirmation || m_closeApproved || m_saveDialog || m_export || m_launch)
        return;
    if (m_documentActive) {
        m_document->append(std::move(m_candidate));
        m_views->setCurrentWidget(m_resultView);
        return;
    }
    const auto publish = [this](bool replace) {
        if (replace) {
            m_resultView->setPage(std::move(m_candidate));
            setResultSaved(false);
            m_views->setCurrentWidget(m_resultView);
        }
        m_candidate.reset();
        updateScannerUi();
    };
    if (m_resultView->page() && !m_resultSaved)
        confirm(tr("Replace scan result?"), tr("The new scan is ready. Replace the unsaved scan result?"),
                tr("Replace"), publish);
    else
        publish(true);
}

void MainWindow::discardResult()
{
    if (!m_discard->isEnabled())
        return;
    if (m_documentActive) {
        if (m_document->count() && !m_resultSaved)
            confirm(tr("Discard PDF document?"), tr("Discard the unsaved PDF document and its pages?"),
                    tr("Discard"), [this](bool discard) { if (discard) clearDocument(); });
        else
            clearDocument();
        return;
    }
    const auto finish = [this](bool discard) {
        if (discard) {
            m_resultView->setPage({});
            setResultSaved(false);
            updateScannerUi();
        }
    };
    if (m_resultSaved)
        finish(true);
    else
        confirm(tr("Discard scan result?"), tr("Discard the unsaved scan result?"), tr("Discard"), finish);
}

void MainWindow::toggleDocument(bool visible)
{
    if (visible && !m_documentActive) {
        m_documentActive = true;
        const auto first = m_resultView->page();
        if (first)
            m_document->append(first);
        else
            setResultSaved(false);
    }
    m_document->setVisible(visible);
    updateScannerUi();
}

void MainWindow::showDocumentPage()
{
    const auto page = m_document->current();
    m_resultView->setPage(page.source, false, page.clockwiseTurns);
    updateScannerUi();
}

void MainWindow::removeDocumentPage()
{
    if (m_document->count() == 1 && !m_resultSaved)
        confirm(tr("Remove the last page?"), tr("Remove the only page from this unsaved PDF document?"),
                tr("Remove"), [this](bool remove) { if (remove) m_document->removeCurrent(); });
    else
        m_document->removeCurrent();
}

void MainWindow::clearDocument()
{
    m_document->clear();
    m_document->hide();
    m_resultView->setDocumentPanelChecked(false);
    m_resultView->setPage({});
    m_documentActive = false;
    setResultSaved(false);
    updateScannerUi();
}

void MainWindow::setResultSaved(bool saved)
{
    m_resultSaved = saved;
    const auto title = m_documentActive ? (saved ? tr("PDF document (saved)") : tr("PDF document"))
                                        : (saved ? tr("Scan result (saved)") : tr("Scan result"));
    m_views->setTabText(m_views->indexOf(m_resultView), title);
    m_actionNotice.clear();
}

void MainWindow::openApplicationSettings()
{
    if (m_applicationSettings)
        return;
    auto *dialog = new ApplicationSettings(this);
    m_applicationSettings = dialog;
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    connect(dialog, &QDialog::finished, this, [this] { m_applicationSettings.clear(); });
    connect(dialog, &ApplicationSettings::targetChanged, this, [this] {
        refreshExternalTarget();
        updateScannerUi();
    });
    dialog->open();
}

void MainWindow::refreshExternalTarget()
{
    m_externalTarget = ExternalApps::configuredTarget();
    m_externalApp = ExternalApps::application(m_externalTarget);
    m_open->setIcon(m_externalApp && !m_externalApp->icon.isNull() ? m_externalApp->icon
        : ToolbarIcons::forButton(*m_open, "open-external"_L1));
}

void MainWindow::openResult()
{
    refreshExternalTarget();
    updateScannerUi();
    if (!m_open->isEnabled())
        return;
    const auto directory = ExternalApps::createHandoff();
    if (!directory) {
        m_actionNotice = tr("A private folder for the external application could not be created.");
        updateScannerUi();
        return;
    }
    m_handoff = Handoff{*m_externalApp, directory};
    ImageExport::Options options;
    options.format = ImageExport::Format::Tiff;
    startExport(ImageExport::start(m_resultView->page(), options, {ExternalApps::handoffPath(*directory), {}}));
    updateScannerUi();
}

void MainWindow::saveResult()
{
    if (!m_save->isEnabled())
        return;
    auto *dialog = m_documentActive ? new SaveDialog(m_document->pages(), this)
                                    : new SaveDialog(m_resultView->page(), this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    m_saveDialog = dialog;
    connect(dialog, &QDialog::finished, this, [this, dialog](int result) {
        m_saveDialog.clear();
        if (result == QDialog::Accepted) {
            if (dialog->pdfSelected()) {
                auto pages = m_documentActive ? m_document->pages() : QList<PdfExport::Page>{{m_resultView->page(), 0}};
                startExport(PdfExport::start(std::move(pages), dialog->pdfOptions(), dialog->destination()));
            } else {
                startExport(ImageExport::start(m_resultView->page(), dialog->options(), dialog->destination()));
            }
        }
        updateScannerUi();
    });
    dialog->open();
    updateScannerUi();
}

void MainWindow::startExport(const ImageExport::Task &task)
{
    m_exportStatus = task.status;
    m_export = new QFutureWatcher<ImageExport::Error>(this);
    connect(m_export, &QFutureWatcher<ImageExport::Error>::finished, this, &MainWindow::finishExport);
    m_export->setFuture(task.result);
    m_exportProgress->start();
}

void MainWindow::finishExport()
{
    m_exportProgress->stop();
    using ImageExport::Error;
    auto result = m_export->result();
    if (m_handoff && result == Error::None && m_exportStatus->cancelled.load(std::memory_order_relaxed))
        result = Error::Cancelled;
    m_export->deleteLater();
    m_export = nullptr;
    m_exportStatus.reset();
    if (m_handoff && result == Error::None) {
        m_launch = new QFutureWatcher<ExternalApps::LaunchError>(this);
        connect(m_launch, &QFutureWatcher<ExternalApps::LaunchError>::finished, this, &MainWindow::finishHandoff);
        m_launch->setFuture(ExternalApps::launch(m_handoff->app.target, std::move(m_handoff->directory)));
        updateScannerUi();
        return;
    }
    m_handoff.reset();
    switch (result) {
    case Error::None:
        setResultSaved(true);
        m_actionNotice = m_documentActive ? tr("PDF document saved.") : tr("Scan saved.");
        break;
    case Error::Cancelled: m_actionNotice = tr("Export cancelled."); break;
    case Error::DestinationChanged: m_actionNotice = tr("The destination changed. Choose the file again."); break;
    case Error::Destination: m_actionNotice = tr("The destination could not be written. Check the folder and free space."); break;
    case Error::SizeLimit: m_actionNotice = tr("The export exceeds a size or memory limit."); break;
    case Error::SourceRead: m_actionNotice = tr("The scan data could not be read."); break;
    case Error::Encode:
    case Error::InvalidOptions:
        m_actionNotice = tr("The selected format could not write the scan.");
        break;
    }
    updateScannerUi();
    if (std::exchange(m_closeAfterExport, false))
        close();
}

void MainWindow::finishHandoff()
{
    using ExternalApps::LaunchError;
    const auto result = m_launch->result();
    m_launch->deleteLater();
    m_launch = nullptr;
    switch (result) {
    case LaunchError::None: m_actionNotice = tr("Scan sent to %1.").arg(m_handoff->app.name); break;
    case LaunchError::Unavailable: m_actionNotice = tr("The target application is no longer available."); break;
    case LaunchError::Portal: m_actionNotice = tr("Flatpak could not share the scan with the target application."); break;
    case LaunchError::Launch: m_actionNotice = tr("The target application could not be opened."); break;
    }
    m_handoff.reset();
    refreshExternalTarget();
    updateScannerUi();
    if (std::exchange(m_closeAfterExport, false))
        close();
}

void MainWindow::closeEvent(QCloseEvent *event)
{
    if (m_confirmation || m_saveDialog || m_applicationSettings) {
        event->ignore();
        return;
    }
    if (m_export || m_launch) {
        m_closeAfterExport = true;
        if (m_exportStatus)
            m_exportStatus->cancelled.store(true, std::memory_order_relaxed);
        updateScannerUi();
        event->ignore();
        return;
    }
    if (!m_closeApproved && m_resultView->page() && !m_resultSaved) {
        event->ignore();
        const auto question = m_documentActive ? tr("Close the application and discard the unsaved PDF document?")
                                               : tr("Close the application and discard the unsaved scan result?");
        confirm(tr("Close NanoScan Studio?"), question,
                tr("Close and discard"), [this](bool closeApproved) {
            if (closeApproved) {
                m_closeApproved = true;
                m_candidate.reset();
                m_scanners.shutdown();
                close();
            } else {
                offerResult();
            }
        });
        return;
    }
    if (!std::exchange(m_closeApproved, true))
        m_scanners.shutdown();
    if (!m_scanners.isSettled()) {
        event->ignore();
        return;
    }
    QSettings settings;
    settings.beginGroup(u"MainWindow"_s);
    settings.setValue(u"geometry"_s, saveGeometry());
    settings.setValue(u"splitter"_s, m_workspace->saveState());
    settings.setValue(u"advancedExpanded"_s, m_advanced->isChecked());
    if (m_documentActive)
        clearDocument();
    QMainWindow::closeEvent(event);
}

} // namespace NanoScanStudio

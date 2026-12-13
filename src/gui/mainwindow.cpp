// SPDX-License-Identifier: GPL-3.0-or-later
#include "mainwindow.h"

#include "scanview.h"
#include "scannerdialog.h"
#include "scanneroptions.h"

#include <QApplication>
#include <QCloseEvent>
#include <QComboBox>
#include <QFormLayout>
#include <QFrame>
#include <QIcon>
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
#include <QToolButton>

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

QPushButton *unavailableButton(const QString &name, const QString &icon, const QString &tooltip, QWidget *parent)
{
    auto *button = new QPushButton(QIcon::fromTheme(icon), name, parent);
    button->setToolTip(tooltip);
    button->setEnabled(false);
    return button;
}

QPushButton *scanButton(const QString &name, const QString &icon, const QString &tooltip,
                        QStyle::StandardPixmap fallback, QWidget *parent)
{
    auto *button = unavailableButton(name, icon, tooltip, parent);
    if (button->icon().isNull())
        button->setIcon(button->style()->standardIcon(fallback, nullptr, button));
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
    m_views->addTab(new ScanView(ScanView::Kind::Preview, m_views), tr("Scan preview"));
    m_resultView = new ScanView(ScanView::Kind::Result, m_views);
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
    connect(&m_scanners, &ScannerSession::settled, this, &QWidget::close, Qt::QueuedConnection);
    connect(&m_scanners, &ScannerSession::pageReady, this, [this](const auto &page) {
        m_candidate = page;
        offerResult();
    });
    rebuildPicker();
    updateScannerUi();
}

void MainWindow::showEvent(QShowEvent *event)
{
    QMainWindow::showEvent(event);
    if (std::exchange(m_firstShow, false))
        QTimer::singleShot(0, &m_scanners, &ScannerSession::restoreConnection);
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
    auto *manage = new QPushButton(QIcon::fromTheme(u"scanner"_s), tr("Manage scanners"), bar);
    manage->setObjectName(u"manageScanners"_s);
    manage->setToolTip(tr("Search for scanners and manage known devices."));
    connect(manage, &QPushButton::clicked, this, &MainWindow::manageScanners);
    row->addWidget(manage);
    row->addWidget(unavailableButton(tr("Settings"), u"configure"_s,
                                    tr("Application preferences are unavailable in this version."), bar));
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
    form->addRow(tr("Scan profile"), unavailableChoice(placeholder, tr("Profile selection is unavailable in this version."), panel));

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
    form->addRow(tr("Scan area"), unavailableChoice(placeholder, tr("Interactive scan area selection is unavailable in this version."), panel));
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
    captureRow->addWidget(scanButton(tr("Preview"), u"view-preview"_s, tr("Preview capture requires the interactive preview."),
                                     QStyle::SP_FileDialogContentsView, capture));
    m_scan = scanButton(tr("Scan"), u"document-scan"_s, tr("Acquire a scan with the current settings."), QStyle::SP_DriveHDIcon, capture);
    m_scan->setObjectName(u"startScan"_s);
    captureRow->addWidget(m_scan);
    connect(m_scan, &QPushButton::clicked, &m_scanners, &ScannerSession::scan);
    m_cancel = scanButton(tr("Cancel"), u"process-stop"_s, tr("Cancel the active scan."), QStyle::SP_MediaStop, capture);
    m_cancel->setObjectName(u"cancelScan"_s);
    captureRow->addWidget(m_cancel);
    connect(m_cancel, &QPushButton::clicked, &m_scanners, &ScannerSession::cancel);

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
    m_discard = scanButton(tr("Discard"), u"user-trash"_s, tr("Discard the current scan result."), QStyle::SP_TrashIcon, result);
    m_discard->setObjectName(u"discardResult"_s);
    resultRow->addWidget(m_discard);
    connect(m_discard, &QPushButton::clicked, this, &MainWindow::discardResult);
    resultRow->addWidget(scanButton(tr("Save…"), u"document-save"_s, tr("Saving requires export support."),
                                    QStyle::SP_DialogSaveButton, result));
    return new ScanActionBar(capture, activity, result, this);
}

void MainWindow::rebuildPicker()
{
    const QSignalBlocker blocker(m_picker);
    m_picker->clear();
    for (const auto &device : m_scanners.known())
        m_picker->addItem(device.name, device.id);
    m_picker->setCurrentIndex(m_picker->findData(m_scanners.selected()));
    updateScannerUi();
}

void MainWindow::updateScannerUi()
{
    m_picker->setEnabled(m_scanners.available() && !m_scanners.known().isEmpty());
    m_connection->setText(m_scanners.connectionText());
    m_scan->setEnabled(m_scanners.canScan() && !m_confirmation);
    m_cancel->setEnabled(m_scanners.canCancel());
    m_discard->setEnabled(m_resultView->page() && !m_scanners.isCapturing() && !m_confirmation && !m_closeApproved);
    m_scanStatus->setText(m_scanners.status());
    m_scanStatus->setToolTip(m_scanners.status());

    const bool running = m_scanners.isCapturing();
    const auto progress = m_scanners.progress();
    const bool determinate = running && progress && progress->total;
    m_progress->setEnabled(running);
    m_progress->setTextVisible(determinate);
    m_progress->setRange(0, running && !determinate ? 0 : 1000);
    m_progress->setValue(determinate ? int(progress->bytes * 1000 / *progress->total) : 0);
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
    if (!m_candidate || m_confirmation || m_closeApproved)
        return;
    const auto publish = [this](bool replace) {
        if (replace) {
            m_resultView->setPage(std::move(m_candidate));
            m_views->setCurrentWidget(m_resultView);
        }
        m_candidate.reset();
    };
    if (m_resultView->page())
        confirm(tr("Replace scan result?"), tr("The new scan is ready. Replace the unsaved scan result?"),
                tr("Replace"), publish);
    else
        publish(true);
}

void MainWindow::discardResult()
{
    if (!m_resultView->page() || m_scanners.isCapturing() || m_confirmation)
        return;
    confirm(tr("Discard scan result?"), tr("Discard the unsaved scan result?"), tr("Discard"), [this](bool discard) {
        if (discard)
            m_resultView->setPage({});
    });
}

void MainWindow::closeEvent(QCloseEvent *event)
{
    if (m_confirmation) {
        event->ignore();
        return;
    }
    if (!m_closeApproved && m_resultView->page()) {
        event->ignore();
        confirm(tr("Close NanoScan Studio?"), tr("Close the application and discard the unsaved scan result?"),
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
    QMainWindow::closeEvent(event);
}

} // namespace NanoScanStudio

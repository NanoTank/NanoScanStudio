// SPDX-License-Identifier: GPL-3.0-or-later
#include "mainwindow.h"

#include "scanview.h"

#include <QApplication>
#include <QCloseEvent>
#include <QComboBox>
#include <QFormLayout>
#include <QFrame>
#include <QIcon>
#include <QLabel>
#include <QProgressBar>
#include <QPushButton>
#include <QScreen>
#include <QScrollArea>
#include <QSettings>
#include <QShortcut>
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

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent)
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
    auto *views = new QTabWidget(m_workspace);
    views->setObjectName(u"scanViews"_s);
    views->setDocumentMode(true);
    views->addTab(new ScanView(ScanView::Kind::Preview, views), tr("Scan preview"));
    views->addTab(new ScanView(ScanView::Kind::Result, views), tr("Scan result"));
    m_workspace->addWidget(views);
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
}

QWidget *MainWindow::createDeviceBar()
{
    auto *bar = new QWidget(this);
    auto *row = new QHBoxLayout(bar);
    row->setContentsMargins(0, 0, 0, 0);

    auto *label = new QLabel(tr("&Scanner"), bar);
    auto *picker = unavailableChoice(tr("No scanner selected"), tr("Scanner selection is unavailable in this version."), bar);
    picker->setObjectName(u"scannerPicker"_s);
    picker->setMinimumContentsLength(19);
    picker->setMaximumWidth(500);
    picker->setAccessibleName(tr("Scanner"));
    label->setBuddy(picker);

    auto *connection = new QLabel(tr("Disconnected"), bar);
    connection->setObjectName(u"connectionStatus"_s);
    connection->setToolTip(tr("Scanner connection is unavailable in this version."));

    row->addWidget(label);
    row->addWidget(picker, 2);
    row->addWidget(connection);
    row->addStretch(3);
    row->addWidget(unavailableButton(tr("Manage scanners"), u"scanner"_s,
                                    tr("Scanner management is unavailable in this version."), bar));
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

    const auto deviceTooltip = tr("Scanner options are unavailable in this version.");
    const auto placeholder = u"—"_s;

    auto *form = settingsForm(layout);
    form->addRow(tr("Scan profile"), unavailableChoice(placeholder, tr("Profile selection is unavailable in this version."), panel));
    for (const auto &name : {tr("Source"), tr("Resolution"), tr("Color mode"), tr("Bit depth"),
                             tr("Paper size"), tr("Scan area")})
        form->addRow(name, unavailableChoice(placeholder, deviceTooltip, panel));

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

    auto *details = new QLabel(tr("Advanced options will appear when a scanner can supply them."), panel);
    details->setObjectName(u"advancedDetails"_s);
    details->setWordWrap(true);
    details->hide();
    layout->addWidget(details);
    connect(m_advanced, &QToolButton::toggled, details, &QWidget::setVisible);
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
    const auto message = tr("Scan actions are unavailable in this version.");
    captureRow->addWidget(scanButton(tr("Preview"), u"view-preview"_s, message, QStyle::SP_FileDialogContentsView, capture));
    captureRow->addWidget(scanButton(tr("Scan"), u"document-scan"_s, message, QStyle::SP_DriveHDIcon, capture));
    captureRow->addWidget(scanButton(tr("Cancel"), u"process-stop"_s, tr("There is no active scan to cancel."),
                                     QStyle::SP_MediaStop, capture));

    auto *activity = new QWidget;
    auto *activityRow = new QHBoxLayout(activity);
    activityRow->setContentsMargins(0, 0, 0, 0);
    auto *status = new QLabel(tr("No scan running"), activity);
    auto *progress = new QProgressBar(activity);
    progress->setObjectName(u"scanProgress"_s);
    progress->setAccessibleName(tr("Scan progress"));
    progress->setValue(0);
    progress->setTextVisible(false);
    progress->setEnabled(false);
    progress->setMinimumWidth(12 * status->fontMetrics().height());
    progress->setMinimumHeight(qMax(progress->sizeHint().height(), status->fontMetrics().height()));
    activityRow->addWidget(status);
    activityRow->addWidget(progress, 1);

    auto *result = new QWidget;
    auto *resultRow = new QHBoxLayout(result);
    resultRow->setContentsMargins(0, 0, 0, 0);
    const auto noResult = tr("There is no scan result yet.");
    resultRow->addWidget(scanButton(tr("Discard"), u"user-trash"_s, noResult, QStyle::SP_TrashIcon, result));
    resultRow->addWidget(scanButton(tr("Save…"), u"document-save"_s, noResult, QStyle::SP_DialogSaveButton, result));
    return new ScanActionBar(capture, activity, result, this);
}

void MainWindow::closeEvent(QCloseEvent *event)
{
    QSettings settings;
    settings.beginGroup(u"MainWindow"_s);
    settings.setValue(u"geometry"_s, saveGeometry());
    settings.setValue(u"splitter"_s, m_workspace->saveState());
    settings.setValue(u"advancedExpanded"_s, m_advanced->isChecked());
    QMainWindow::closeEvent(event);
}

} // namespace NanoScanStudio

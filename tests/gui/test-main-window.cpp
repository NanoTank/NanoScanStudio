// SPDX-License-Identifier: GPL-3.0-or-later
#include "mainwindow.h"

#include <QAction>
#include <QComboBox>
#include <QLabel>
#include <QLayout>
#include <QLineEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QToolTip>
#include <QScrollArea>
#include <QScrollBar>
#include <QSettings>
#include <QSplitter>
#include <QDoubleSpinBox>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QToolBar>
#include <QToolButton>
#include <QtTest>

using NanoScanStudio::MainWindow;
using namespace Qt::StringLiterals;

class TestMainWindow final : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase()
    {
        QVERIFY(m_settings.isValid());
        qApp->setOrganizationName(u"NanoTank"_s);
        qApp->setApplicationName(u"NanoScanStudioGuiTest"_s);
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, m_settings.path());
    }

    void init()
    {
        QSettings().clear();
    }

    void layoutAndAvailability()
    {
        MainWindow window;
        window.resize(2600, 840);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));

        const auto *splitter = window.findChild<QSplitter *>(u"workspace"_s);
        const auto *scroll = window.findChild<QScrollArea *>(u"settingsPane"_s);
        const auto *views = window.findChild<QTabWidget *>(u"scanViews"_s);
        QVERIFY(views && views->currentWidget());
        const auto *canvas = views->currentWidget()->findChild<QWidget *>(u"imageCanvas"_s);
        const auto *details = window.findChild<QWidget *>(u"advancedDetails"_s);
        const auto *picker = window.findChild<QComboBox *>(u"scannerPicker"_s);
        const auto *connection = window.findChild<QLabel *>(u"connectionStatus"_s);
        QVERIFY(splitter && scroll && canvas && details && picker && connection);
        QVERIFY(canvas->width() > scroll->width());
        QVERIFY(!details->isVisible());
        QVERIFY(picker->width() >= 300 && picker->width() <= 500);
        QCOMPARE(connection->x(), picker->geometry().right() + 1 + picker->parentWidget()->layout()->spacing());
        const auto largeCanvas = canvas->size();

        window.resize(760, 300);
        QTRY_VERIFY(canvas->width() < largeCanvas.width());
        QVERIFY(canvas->isVisible());
        QVERIFY(canvas->height() > 0);
        QVERIFY(scroll->verticalScrollBar()->maximum() > 0);
        QCOMPARE(scroll->horizontalScrollBar()->maximum(), 0);

        auto choices = scroll->findChildren<const QComboBox *>();
        choices.append(picker);
        QCOMPARE(choices.size(), 8);
        for (auto *choice : choices) {
            QVERIFY(!choice->isEnabled());
            if (choice->objectName() == "scanProfilePicker"_L1) {
                QCOMPARE(choice->currentText(), u"Current settings"_s);
                QCOMPARE(choice->count(), 1);
                continue;
            }
            if (choice->objectName() == "scanPasses"_L1) {
                QCOMPARE(choice->count(), 3);
                QCOMPARE(choice->currentData().toInt(), 1);
                continue;
            }
            QCOMPARE(choice->count(), 0);
            QVERIFY(!choice->placeholderText().isEmpty());
            QVERIFY(!choice->toolTip().isEmpty());
        }
        const auto *histogramChannel = window.findChild<QComboBox *>(u"histogramChannel"_s);
        QVERIFY(histogramChannel && !histogramChannel->isEnabled() && !histogramChannel->isVisible());
        QCOMPARE(histogramChannel->count(), 0);
        QVERIFY(scroll->findChild<QDoubleSpinBox *>(u"safetyMargin"_s));
        const auto commands = window.findChildren<QPushButton *>();
        QCOMPARE(commands.size(), 8);
        for (auto *command : commands) {
            QCOMPARE(command->isEnabled(), command->objectName() == "manageScanners"_L1
                         || command->objectName() == "applicationSettings"_L1);
            QVERIFY(!command->toolTip().isEmpty());
        }
        const auto *progress = window.findChild<QProgressBar *>(u"scanProgress"_s);
        QVERIFY(progress && !progress->isEnabled());
        QCOMPARE(progress->value(), 0);
    }

    void independentViewsAndActions()
    {
        MainWindow window;
        window.resize(1380, 740);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *views = window.findChild<QTabWidget *>(u"scanViews"_s);
        auto *bar = window.findChild<QWidget *>(u"scanActionBar"_s);
        auto *progress = window.findChild<QProgressBar *>(u"scanProgress"_s);
        QVERIFY(views && bar && progress);
        QCOMPARE(views->count(), 2);
        QCOMPARE(views->currentIndex(), 0);
        QCOMPARE(views->tabText(0), u"Scan preview"_s);
        QCOMPARE(views->tabText(1), u"Scan result"_s);

        auto *previewZoom = views->widget(0)->findChild<QDoubleSpinBox *>(u"zoomPercent"_s);
        auto *resultZoom = views->widget(1)->findChild<QDoubleSpinBox *>(u"zoomPercent"_s);
        QVERIFY(previewZoom && resultZoom && previewZoom != resultZoom);
        for (int i = 0; i < views->count(); ++i) {
            const auto *page = views->widget(i);
            const auto *tools = page->findChild<QToolBar *>();
            QVERIFY(page->findChild<QWidget *>(u"imageCanvas"_s));
            QVERIFY(tools && tools->actions().size() == (i == 0 ? 2 : 6));
            for (const auto *action : tools->actions())
                QCOMPARE(action->isEnabled(), action->objectName() == "togglePdfPages"_L1);
        }

        const auto buttons = bar->findChildren<QPushButton *>();
        QStringList labels;
        QList<QPoint> positions;
        for (const auto *button : buttons) {
            QVERIFY(button->isVisible() && !button->isEnabled() && !button->icon().isNull());
            labels.append(button->text());
            positions.append(button->mapTo(&window, QPoint()));
        }
        QCOMPARE(labels, QStringList({u"Preview"_s, u"Scan"_s, u"Cancel"_s, u"Discard"_s, u"Open in"_s, u"Save…"_s}));
        auto *open = window.findChild<QPushButton *>(u"openExternal"_s);
        QVERIFY(open && !open->isEnabled());
        QCOMPARE(open->layoutDirection(), Qt::RightToLeft);
        const auto openCenter = open->rect().center();
        QHelpEvent tooltip(QEvent::ToolTip, openCenter, open->mapToGlobal(openCenter));
        QApplication::sendEvent(open, &tooltip);
        QVERIFY(QToolTip::isVisible());
        QCOMPARE(QToolTip::text(), u"Set a target application in Settings."_s);
        QToolTip::hideText();
        const int progressX = progress->mapTo(&window, QPoint()).x();
        const int progressEnd = progressX + progress->width();
        QVERIFY(positions[0].x() < positions[1].x() && positions[1].x() < positions[2].x());
        QVERIFY(positions[3].x() < positions[4].x() && positions[4].x() < positions[5].x());
        QVERIFY(positions[2].x() + buttons[2]->width() <= progressX);
        QVERIFY(progressEnd <= positions[3].x());
        const int largeProgress = progress->width();

        const auto typeZoom = [](QDoubleSpinBox *zoom, const QString &value) {
            auto *editor = zoom->findChild<QLineEdit *>();
            editor->setFocus();
            editor->selectAll();
            QTest::keyClicks(editor, value);
            QTest::keyClick(editor, Qt::Key_Return);
        };
        typeZoom(previewZoom, u"175"_s);
        QCOMPARE(previewZoom->value(), 175);
        views->setCurrentIndex(1);
        QCOMPARE(resultZoom->value(), 100);
        typeZoom(resultZoom, u"250"_s);
        QCOMPARE(resultZoom->value(), 250);
        for (qsizetype i = 0; i < buttons.size(); ++i)
            QCOMPARE(buttons.at(i)->mapTo(&window, QPoint()), positions.at(i));
        views->setCurrentIndex(0);
        QCOMPARE(previewZoom->value(), 175);

        window.resize(window.minimumSizeHint().width(), 480);
        QTRY_VERIFY(progress->width() < largeProgress);
        const int capturesY = buttons[0]->mapTo(&window, QPoint()).y();
        QCOMPARE(buttons[5]->mapTo(&window, QPoint()).y(), capturesY);
        QVERIFY(progress->mapTo(&window, QPoint()).y() > capturesY);
        const auto compactProgress = progress->geometry();
        views->setCurrentIndex(1);
        QCOMPARE(resultZoom->value(), 250);
        QCOMPARE(progress->geometry(), compactProgress);
    }

    void keyboardAndPersistence()
    {
        QSize previousSize;
        QList<int> previousSplit;
        {
            MainWindow window;
            window.resize(760, 520);
            window.show();
            QVERIFY(QTest::qWaitForWindowExposed(&window));

            auto *splitter = window.findChild<QSplitter *>(u"workspace"_s);
            QVERIFY(splitter && splitter->handle(1));
            const int before = splitter->sizes().front();
            auto *divider = splitter->handle(1);
            divider->setFocus();
            QTRY_VERIFY(divider->hasFocus());
            QTest::keyClick(divider, Qt::Key_Right);
            QVERIFY(splitter->sizes().front() > before);
            previousSplit = splitter->sizes();

            auto *advanced = window.findChild<QToolButton *>(u"advancedSettings"_s);
            const auto *details = window.findChild<QWidget *>(u"advancedDetails"_s);
            QVERIFY(advanced && details && !details->isVisible());
            advanced->setFocus();
            QTest::keyClick(advanced, Qt::Key_Space);
            QTRY_VERIFY(details->isVisible());
            previousSize = window.size();
            QVERIFY(window.close());
        }

        MainWindow restored;
        restored.show();
        QVERIFY(QTest::qWaitForWindowExposed(&restored));
        const auto *splitter = restored.findChild<QSplitter *>(u"workspace"_s);
        const auto *details = restored.findChild<QWidget *>(u"advancedDetails"_s);
        QVERIFY(splitter && details);
        QCOMPARE(restored.size(), previousSize);
        QCOMPARE(splitter->sizes(), previousSplit);
        QVERIFY(!details->isVisible());
    }

    void toolbarIconPalette()
    {
        MainWindow window;
        auto colors = window.palette();
        colors.setColor(QPalette::Window, Qt::white);
        colors.setColor(QPalette::Button, Qt::white);
        window.setPalette(colors);
        const auto *scan = window.findChild<QPushButton *>(u"startScan"_s);
        const auto *zoom = window.findChild<QToolButton *>(u"zoomIn"_s);
        const auto *histogram = window.findChild<QAction *>(u"toggleDiagnostics"_s);
        QVERIFY(scan && zoom && histogram);

        const auto image = [](const QIcon &icon) { return icon.pixmap(QSize(24, 24)).toImage(); };
        const auto lightScan = image(scan->icon());
        const auto lightZoom = image(zoom->icon());
        const auto lightHistogram = image(histogram->icon());
        QVERIFY(!lightScan.isNull() && !lightZoom.isNull() && !lightHistogram.isNull());

        colors.setColor(QPalette::Window, Qt::black);
        colors.setColor(QPalette::Button, Qt::black);
        window.setPalette(colors);
        QVERIFY(image(scan->icon()) != lightScan);
        QVERIFY(image(zoom->icon()) != lightZoom);
        QVERIFY(image(histogram->icon()) != lightHistogram);
        for (const auto *toolbar : window.findChildren<QToolBar *>()) {
            for (const auto *action : toolbar->actions())
                QVERIFY(!image(action->icon()).isNull());
        }
        QVERIFY(!scan->isEnabled() && !histogram->isEnabled());
    }

    void canvasPalette_data()
    {
        QTest::addColumn<QColor>("paper");
        QTest::addColumn<QColor>("text");
        QTest::newRow("light") << QColor("#f8f8f8") << QColor("#282828");
        QTest::newRow("dark") << QColor("#24262a") << QColor("#eeeeee");
    }

    void canvasPalette()
    {
        QFETCH(QColor, paper);
        QFETCH(QColor, text);
        MainWindow window;
        auto palette = window.palette();
        palette.setColor(QPalette::Base, paper);
        palette.setColor(QPalette::Text, text);
        window.setPalette(palette);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));

        auto *views = window.findChild<QTabWidget *>(u"scanViews"_s);
        QVERIFY(views);
        for (int i = 0; i < views->count(); ++i) {
            views->setCurrentIndex(i);
            auto *canvas = views->currentWidget()->findChild<QWidget *>(u"imageCanvas"_s);
            QVERIFY(canvas && canvas->isVisible());
            const auto pixmap = canvas->grab();
            const auto dpr = pixmap.devicePixelRatio();
            QCOMPARE(dpr, window.devicePixelRatioF());
            QVERIFY(dpr >= 1);
            QCOMPARE(pixmap.toImage().pixelColor(qRound(10 * dpr), qRound(10 * dpr)), paper);
        }
    }

private:
    QTemporaryDir m_settings;
};

QTEST_MAIN(TestMainWindow)
#include "test-main-window.moc"

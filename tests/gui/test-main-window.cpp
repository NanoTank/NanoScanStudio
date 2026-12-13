// SPDX-License-Identifier: GPL-3.0-or-later
#include "mainwindow.h"

#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QSettings>
#include <QSplitter>
#include <QTemporaryDir>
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
        window.resize(1380, 840);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));

        const auto *splitter = window.findChild<QSplitter *>(u"workspace"_s);
        const auto *scroll = window.findChild<QScrollArea *>(u"settingsPane"_s);
        const auto *canvas = window.findChild<QWidget *>(u"previewCanvas"_s);
        const auto *details = window.findChild<QLabel *>(u"advancedDetails"_s);
        QVERIFY(splitter && scroll && canvas && details);
        QVERIFY(canvas->width() > scroll->width());
        QVERIFY(!details->isVisible());
        const auto largeCanvas = canvas->size();

        window.resize(760, 420);
        QTRY_VERIFY(canvas->width() < largeCanvas.width());
        QVERIFY(canvas->isVisible());
        QVERIFY(canvas->height() > 0);
        QVERIFY(scroll->verticalScrollBar()->maximum() > 0);
        QCOMPARE(scroll->horizontalScrollBar()->maximum(), 0);

        const auto choices = window.findChildren<QComboBox *>();
        QCOMPARE(choices.size(), 9);
        for (auto *choice : choices) {
            QVERIFY(!choice->isEnabled());
            QCOMPARE(choice->count(), 0);
            QVERIFY(!choice->placeholderText().isEmpty());
            QVERIFY(!choice->toolTip().isEmpty());
        }
        const auto fields = window.findChildren<QLineEdit *>();
        QCOMPARE(fields.size(), 2);
        for (auto *field : fields)
            QVERIFY(!field->isEnabled() && field->text().isEmpty());
        const auto commands = window.findChildren<QPushButton *>();
        QCOMPARE(commands.size(), 6);
        for (auto *command : commands)
            QVERIFY(!command->isEnabled() && !command->toolTip().isEmpty());
        const auto tools = window.findChildren<QToolButton *>();
        QCOMPARE(tools.size(), 8);
        for (auto *tool : tools)
            QCOMPARE(tool->isEnabled(), tool->objectName() == "advancedSettings"_L1);
        const auto *progress = window.findChild<QProgressBar *>(u"scanProgress"_s);
        QVERIFY(progress && !progress->isEnabled());
        QCOMPARE(progress->value(), 0);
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
            const auto *details = window.findChild<QLabel *>(u"advancedDetails"_s);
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
        const auto *details = restored.findChild<QLabel *>(u"advancedDetails"_s);
        QVERIFY(splitter && details);
        QCOMPARE(restored.size(), previousSize);
        QCOMPARE(splitter->sizes(), previousSplit);
        QVERIFY(details->isVisible());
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

        auto *canvas = window.findChild<QWidget *>(u"previewCanvas"_s);
        QVERIFY(canvas);
        const auto pixmap = canvas->grab();
        const auto dpr = pixmap.devicePixelRatio();
        QCOMPARE(dpr, window.devicePixelRatioF());
        QVERIFY(dpr >= 1);
        QCOMPARE(pixmap.toImage().pixelColor(qRound(10 * dpr), qRound(10 * dpr)), paper);
    }

private:
    QTemporaryDir m_settings;
};

QTEST_MAIN(TestMainWindow)
#include "test-main-window.moc"

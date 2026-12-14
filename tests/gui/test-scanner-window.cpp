// SPDX-License-Identifier: GPL-3.0-or-later
#include "mainwindow.h"
#include "imagecanvas.h"
#include "scanview.h"
#include "scangeometry.h"

#include <QAction>
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QInputDialog>
#include <QLabel>
#include <QJsonArray>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QSettings>
#include <QDoubleSpinBox>
#include <QSemaphore>
#include <QSpinBox>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QThreadPool>
#include <QToolButton>
#include <QTranslator>
#include <QtTest>

using namespace NanoScanStudio;
using namespace Qt::StringLiterals;

namespace {

constexpr int WaitMs = 5000;

template<typename T>
T *named(const QObject &parent, QLatin1StringView name)
{
    return parent.findChild<T *>(QString(name));
}

QPushButton *button(const QObject &parent, QLatin1StringView name)
{
    return named<QPushButton>(parent, name);
}

QMessageBox *confirmation(const QWidget &window)
{
    for (auto *box : window.findChildren<QMessageBox *>()) {
        if (box->isVisible())
            return box;
    }
    return nullptr;
}

void decide(QMessageBox *box, bool approve)
{
    for (auto *action : box->buttons()) {
        if (box->buttonRole(action) == (approve ? QMessageBox::DestructiveRole : QMessageBox::RejectRole)) {
            action->click();
            return;
        }
    }
}

ScanView *resultView(const MainWindow &window)
{
    const auto *tabs = named<QTabWidget>(window, "scanViews"_L1);
    return qobject_cast<ScanView *>(tabs->widget(1));
}

ScannerController::Options options()
{
    return {QStringLiteral(PRODUCTION_WORKER), {}};
}

void remember(const QString &id)
{
    QSettings().setValue(u"Scanners/registry"_s, QVariantMap{
        {u"devices"_s, QVariantList{QVariantMap{{u"id"_s, id}, {u"name"_s, u"Fixture scanner"_s}}}},
        {u"selected"_s, id},
    });
}

void activate(QComboBox *choice, int index)
{
    choice->setCurrentIndex(index);
    emit choice->activated(index);
}

int choiceFor(const QComboBox *choice, const QString &value)
{
    for (int i = 0; i < choice->count(); ++i) {
        if (choice->itemData(i).value<QJsonValue>().toString() == value)
            return i;
    }
    return -1;
}

void enter(QLineEdit *field, const QString &value)
{
    field->setFocus();
    field->selectAll();
    QTest::keyClicks(field, value);
    QTest::keyClick(field, Qt::Key_Return);
}

struct Env
{
    const char *key;
    QByteArray previous;
    Env(const char *variable, QByteArray value) : key(variable), previous(qgetenv(variable)) { qputenv(key, value); }
    ~Env()
    {
        if (previous.isNull())
            qunsetenv(key);
        else
            qputenv(key, previous);
    }
};

} // namespace

class TestScannerWindow final : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase()
    {
        QVERIFY(m_settings.isValid());
        QLocale::setDefault(QLocale::c());
        qApp->setOrganizationName(u"NanoTank"_s);
        qApp->setApplicationName(u"NanoScanStudioGuiFlowTest"_s);
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, m_settings.path());
    }

    void init()
    {
        QSettings().clear();
        m_cache = std::make_unique<Env>("XDG_CACHE_HOME", QFile::encodeName(m_settings.path()));
        if (!qEnvironmentVariableIsSet("NANOSCAN_GUI_PHYSICAL"))
            m_sane = std::make_unique<Env>("SANE_CONFIG_DIR", VIRTUAL_SANE_CONFIG);
    }

    void cleanup()
    {
        QThreadPool::globalInstance()->waitForDone();
        m_sane.reset();
        m_cache.reset();
    }

    void discoveryAndRememberedDevices()
    {
        {
            MainWindow window(nullptr, options());
            window.show();
            QVERIFY(QTest::qWaitForWindowExposed(&window));
            const auto *connection = named<QLabel>(window, "connectionStatus"_L1);
            QVERIFY(connection);
            QCOMPARE(connection->text(), u"Disconnected"_s);
            QVERIFY(!button(window, "startScan"_L1)->isEnabled());

            button(window, "manageScanners"_L1)->click();
            auto *dialog = named<QDialog>(window, "scannerDialog"_L1);
            QVERIFY(dialog && dialog->isVisible());
            auto *found = named<QListWidget>(*dialog, "discoveredScanners"_L1);
            auto *known = named<QListWidget>(*dialog, "knownScanners"_L1);
            QVERIFY(found && known);
            QCOMPARE(found->count(), 0);
            QVERIFY(button(*dialog, "searchScanners"_L1)->isEnabled());
            button(*dialog, "searchScanners"_L1)->click();
            QTRY_COMPARE_WITH_TIMEOUT(found->count(), 2, WaitMs);
            found->setCurrentRow(0);
            button(*dialog, "addScanner"_L1)->click();
            QTRY_COMPARE_WITH_TIMEOUT(connection->text(), u"Connected"_s, WaitMs);
            QCOMPARE(known->count(), 1);
            found->setCurrentRow(1);
            button(*dialog, "addScanner"_L1)->click();
            QTRY_VERIFY_WITH_TIMEOUT(button(window, "startScan"_L1)->isEnabled(), WaitMs);
            QCOMPARE(known->count(), 2);
            known->setCurrentRow(1);
            button(*dialog, "renameScanner"_L1)->click();
            auto *rename = named<QInputDialog>(*dialog, "scannerNameDialog"_L1);
            QVERIFY(rename);
            rename->setTextValue(u"Second fixture"_s);
            auto *actions = rename->findChild<QDialogButtonBox *>();
            QVERIFY(actions);
            actions->button(QDialogButtonBox::Ok)->click();
            auto *picker = named<QComboBox>(window, "scannerPicker"_L1);
            QTRY_COMPARE(picker->currentText(), u"Second fixture"_s);
            dialog->reject();
            window.close();
            QTRY_VERIFY_WITH_TIMEOUT(!window.isVisible(), WaitMs);
        }

        // If this worker receives discovery, the fixture terminates it.
        const Env preload("LD_PRELOAD", CAPTURE_FIXTURE);
        const Env direct("NANOSCAN_CAPTURE_FIXTURE", "direct-only");
        MainWindow reopened(nullptr, options());
        reopened.show();
        QTRY_VERIFY_WITH_TIMEOUT(button(reopened, "startScan"_L1)->isEnabled(), WaitMs);
        const auto *picker = named<QComboBox>(reopened, "scannerPicker"_L1);
        QCOMPARE(picker->count(), 2);
        QCOMPARE(picker->currentText(), u"Second fixture"_s);
        button(reopened, "manageScanners"_L1)->click();
        auto *dialog = named<QDialog>(reopened, "scannerDialog"_L1);
        auto *known = named<QListWidget>(*dialog, "knownScanners"_L1);
        known->setCurrentRow(0);
        button(*dialog, "removeScanner"_L1)->click();
        QCOMPARE(known->count(), 1);
        QCOMPARE(picker->currentText(), u"Second fixture"_s);
        dialog->reject();
        reopened.close();
        QTRY_VERIFY_WITH_TIMEOUT(!reopened.isVisible(), WaitMs);
    }

    void dynamicOptions()
    {
        remember(u"test:0"_s);
        MainWindow window(nullptr, options());
        window.show();
        QTRY_VERIFY_WITH_TIMEOUT(button(window, "startScan"_L1)->isEnabled(), WaitMs);
        auto *depth = named<QComboBox>(window, "option-depth"_L1);
        QVERIFY(depth && depth->isEnabled());
        QCOMPARE(depth->count(), 3);
        auto *resolution = named<QLineEdit>(window, "option-resolution"_L1);
        QVERIFY(resolution && resolution->toolTip().contains("1200"_L1));
        enter(resolution, u"75"_s);
        QTRY_VERIFY_WITH_TIMEOUT(button(window, "startScan"_L1)->isEnabled()
                                 && named<QLineEdit>(window, "option-resolution"_L1)->text() == "75"_L1, WaitMs);

        auto *advanced = named<QToolButton>(window, "advancedSettings"_L1);
        advanced->click();
        auto *planes = named<QComboBox>(window, "option-three-pass"_L1);
        QVERIFY(planes && planes->isEnabled());
        auto *mode = named<QComboBox>(window, "option-mode"_L1);
        QVERIFY(mode && choiceFor(mode, u"Gray"_s) >= 0);
        activate(mode, choiceFor(mode, u"Gray"_s));
        QTRY_VERIFY_WITH_TIMEOUT(button(window, "startScan"_L1)->isEnabled()
                                 && !named<QComboBox>(window, "option-three-pass"_L1)->isEnabled(), WaitMs);
        QCOMPARE(named<QComboBox>(window, "option-mode"_L1)->currentText(), u"Grayscale"_s);

        auto *fixed = named<QLineEdit>(window, "option-fixed"_L1);
        QVERIFY(fixed);
        const qint64 word = qRound64(1.234567890625 * 65536);
        enter(fixed, u"1.234567890625"_s);
        QTRY_VERIFY_WITH_TIMEOUT(button(window, "startScan"_L1)->isEnabled(), WaitMs);
        fixed = named<QLineEdit>(window, "option-fixed"_L1);
        QCOMPARE(fixed->text(), u"1.23457"_s);
        QCOMPARE(qRound64(fixed->text().toDouble() * 65536), word);
        enter(fixed, fixed->text());
        QVERIFY(button(window, "startScan"_L1)->isEnabled());
        QCOMPARE(named<QLineEdit>(window, "option-fixed"_L1), fixed);

        auto *inexact = named<QLineEdit>(window, "option-int-inexact"_L1);
        QVERIFY(inexact);
        enter(inexact, u"40"_s);
        QTRY_VERIFY_WITH_TIMEOUT(button(window, "startScan"_L1)->isEnabled()
                                 && named<QLabel>(window, "scanStatus"_L1)->text().contains("adjusted"_L1), WaitMs);
        QVERIFY(named<QLineEdit>(window, "option-int-inexact"_L1)->text() != "40"_L1);

        auto *array = button(window, "option-int-constraint-array-constraint-range"_L1);
        QVERIFY(array && array->isEnabled());
        array->click();
        auto *editor = array->findChild<QDialog *>();
        QVERIFY(editor && editor->isVisible());
        auto *text = editor->findChild<QPlainTextEdit *>();
        auto *actions = editor->findChild<QDialogButtonBox *>();
        QVERIFY(text && actions);
        auto values = text->toPlainText().trimmed().split(u'\n');
        QVERIFY(values.size() > 1);
        values[0] = u"5"_s; // Disallowed by the two-word step.
        text->setPlainText(values.join(u'\n'));
        actions->button(QDialogButtonBox::Apply)->click();
        QVERIFY(editor->isVisible());
        values[0] = u"6"_s;
        text->setPlainText(values.join(u'\n'));
        actions->button(QDialogButtonBox::Apply)->click();
        QTRY_VERIFY_WITH_TIMEOUT(button(window, "startScan"_L1)->isEnabled(), WaitMs);
        array = button(window, "option-int-constraint-array-constraint-range"_L1);
        array->click();
        editor = array->findChild<QDialog *>();
        QCOMPARE(editor->findChild<QPlainTextEdit *>()->toPlainText().section(u'\n', 0, 0), u"6"_s);
        editor->reject();

        window.close();
        QTRY_VERIFY_WITH_TIMEOUT(!window.isVisible(), WaitMs);
    }

    void captureAndKeepResult()
    {
        const Env preload("LD_PRELOAD", CAPTURE_FIXTURE);
        const Env paced("NANOSCAN_CAPTURE_FIXTURE", "virtual-paced");
        remember(u"test:0"_s);
        MainWindow window(nullptr, options());
        window.show();
        auto *scan = button(window, "startScan"_L1);
        auto *cancel = button(window, "cancelScan"_L1);
        auto *discard = button(window, "discardResult"_L1);
        auto *tabs = named<QTabWidget>(window, "scanViews"_L1);
        const auto *progress = named<QProgressBar>(window, "scanProgress"_L1);
        const auto *status = named<QLabel>(window, "scanStatus"_L1);
        auto *result = resultView(window);
        auto *preview = qobject_cast<ScanView *>(tabs->widget(0));
        QVERIFY(scan && cancel && discard && progress && status && result && preview);
        auto *previewZoom = named<QDoubleSpinBox>(*preview, "zoomPercent"_L1);
        previewZoom->setValue(175);

        QTRY_VERIFY_WITH_TIMEOUT(scan->isEnabled(), WaitMs);
        scan->click();
        QTRY_VERIFY_WITH_TIMEOUT(progress->maximum() > 0 && progress->value() > 0, WaitMs);
        QTRY_VERIFY_WITH_TIMEOUT(result->page(), WaitMs);
        const auto first = result->page();
        QCOMPARE(tabs->currentWidget(), result);
        auto *image = result->findChild<ImageCanvas *>();
        QVERIFY(image && image->isVisible() && image->page() == first);
        QVERIFY(image->imageRect().width() <= image->viewport()->width() + 0.001);
        QVERIFY(image->imageRect().height() <= image->viewport()->height() + 0.001);
        QVERIFY(named<QLabel>(*result, "scanMetadata"_L1)->text().contains("16 bit"_L1));
        QCOMPARE(previewZoom->value(), 175);
        QVERIFY(!preview->page());

        named<QToolButton>(window, "advancedSettings"_L1)->click();
        auto *hand = named<QComboBox>(window, "option-hand-scanner"_L1);
        QVERIFY(hand && hand->isEnabled());
        activate(hand, 1);
        QTRY_VERIFY_WITH_TIMEOUT(scan->isEnabled(), WaitMs);
        scan->click();
        QTRY_COMPARE_WITH_TIMEOUT(status->text(), u"Scanning…"_s, WaitMs);
        QTest::qWait(300);
        QCOMPARE(progress->maximum(), 0);
        QVERIFY(cancel->isEnabled());
        cancel->click();
        QTRY_COMPARE_WITH_TIMEOUT(status->text(), u"Scan cancelled."_s, WaitMs);
        QCOMPARE(result->page(), first);
        hand = named<QComboBox>(window, "option-hand-scanner"_L1);
        activate(hand, 0);
        QTRY_VERIFY_WITH_TIMEOUT(scan->isEnabled(), WaitMs);

        auto *readError = named<QComboBox>(window, "option-read-return-value"_L1);
        QVERIFY(readError && choiceFor(readError, u"SANE_STATUS_JAMMED"_s) >= 0);
        activate(readError, choiceFor(readError, u"SANE_STATUS_JAMMED"_s));
        QTRY_VERIFY_WITH_TIMEOUT(scan->isEnabled(), WaitMs);
        scan->click();
        QTRY_COMPARE_WITH_TIMEOUT(status->text(), u"The scanner could not finish the scan."_s, WaitMs);
        QCOMPARE(result->page(), first);
        readError = named<QComboBox>(window, "option-read-return-value"_L1);
        activate(readError, choiceFor(readError, u"Default"_s));
        QTRY_VERIFY_WITH_TIMEOUT(scan->isEnabled(), WaitMs);

        scan->click();
        QTRY_VERIFY_WITH_TIMEOUT(confirmation(window), WaitMs);
        QCOMPARE(result->page(), first);
        decide(confirmation(window), false);
        QCOMPARE(result->page(), first);

        scan->click();
        QTRY_VERIFY_WITH_TIMEOUT(confirmation(window), WaitMs);
        decide(confirmation(window), true);
        QVERIFY(result->page() && result->page() != first);
        const auto replacement = result->page();
        discard->click();
        QTRY_VERIFY(confirmation(window));
        decide(confirmation(window), false);
        QCOMPARE(result->page(), replacement);
        QVERIFY(!window.close());
        QTRY_VERIFY(confirmation(window));
        decide(confirmation(window), false);
        QVERIFY(window.isVisible() && result->page() == replacement);
        discard->click();
        QTRY_VERIFY(confirmation(window));
        decide(confirmation(window), true);
        QVERIFY(!result->page());
        QCOMPARE(previewZoom->value(), 175);

        named<QToolButton>(window, "advancedSettings"_L1)->click();
        QVERIFY(scan->isEnabled());
        scan->click();
        QTRY_VERIFY_WITH_TIMEOUT(result->page(), WaitMs);
        QVERIFY(!window.close());
        QTRY_VERIFY(confirmation(window));
        decide(confirmation(window), true);
        QTRY_VERIFY_WITH_TIMEOUT(!window.isVisible(), WaitMs);
    }

    void saveScanResult()
    {
        const Env preload("LD_PRELOAD", CAPTURE_FIXTURE);
        const Env samples("NANOSCAN_CAPTURE_FIXTURE", "samples");
        remember(u"test:0"_s);
        QTemporaryDir output(m_settings.path() + u"/export-XXXXXX"_s);
        QVERIFY(output.isValid());
        MainWindow window(nullptr, options());
        window.show();
        const auto *tabs = named<QTabWidget>(window, "scanViews"_L1);
        const auto *status = named<QLabel>(window, "scanStatus"_L1);
        const auto *progress = named<QProgressBar>(window, "scanProgress"_L1);
        auto *scan = button(window, "startScan"_L1);
        auto *save = button(window, "saveResult"_L1);
        auto *cancel = button(window, "cancelScan"_L1);
        auto *result = resultView(window);
        QVERIFY(!save->isEnabled());
        QTRY_VERIFY_WITH_TIMEOUT(scan->isEnabled(), WaitMs);
        scan->click();
        QTRY_VERIFY_WITH_TIMEOUT(result->page() && save->isEnabled(), WaitMs);
        const auto page = result->page();
        QCOMPARE(tabs->currentWidget(), result);
        QCOMPARE(page->image().frames.front().depth, 16);

        const auto dialog = [&] {
            for (auto *child : window.findChildren<QDialog *>(u"saveScanDialog"_s))
                if (child->isVisible())
                    return child;
            return static_cast<QDialog *>(nullptr);
        };
        const auto accept = [](QDialog *box) {
            box->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Save)->click();
        };
        const auto folder = [&](QDialog *box, const QString &path) {
            named<QLineEdit>(*box, "exportFolder"_L1)->setText(path);
        };
        const auto name = [&](QDialog *box, const QString &text) {
            named<QLineEdit>(*box, "exportName"_L1)->setText(text);
        };
        save->click();
        QVERIFY(dialog());
        QCOMPARE(named<QComboBox>(*dialog(), "exportFormat"_L1)->currentText(), u"PNG"_s);
        QCOMPARE(named<QComboBox>(*dialog(), "exportDepth"_L1)->currentText(), u"Native (16 bit per channel)"_s);
        folder(dialog(), output.path());
        name(dialog(), u"reference"_s);
        accept(dialog());
        QTRY_COMPARE_WITH_TIMEOUT(status->text(), u"Scan saved."_s, WaitMs);
        const auto png = output.filePath(u"reference.png"_s);
        QVERIFY(QFileInfo::exists(png));
        QCOMPARE(result->page(), page);
        QCOMPARE(tabs->tabText(1), u"Scan result (saved)"_s);
        QVERIFY(save->isEnabled());

        save->click();
        QVERIFY(dialog());
        QCOMPARE(named<QLineEdit>(*dialog(), "exportFolder"_L1)->text(), output.path());
        name(dialog(), u"reference.png"_s);
        const auto originalSize = QFileInfo(png).size();
        QTimer::singleShot(0, &window, [&] {
            if (auto *box = confirmation(window))
                box->reject();
        });
        accept(dialog());
        QVERIFY(dialog());
        QCOMPARE(QFileInfo(png).size(), originalSize);
        QTimer::singleShot(0, &window, [&] {
            if (auto *box = confirmation(window))
                decide(box, true);
        });
        accept(dialog());
        QTRY_VERIFY_WITH_TIMEOUT(!dialog() && save->isEnabled(), WaitMs);
        QCOMPARE(status->text(), u"Scan saved."_s);
        QCOMPARE(result->page(), page);

        // Hold one worker slot so cancellation through the real action bar is deterministic.
        auto *pool = QThreadPool::globalInstance();
        pool->waitForDone();
        const int threads = pool->maxThreadCount();
        pool->setMaxThreadCount(1);
        QSemaphore gate;
        pool->start([&] { gate.acquire(); });
        const auto unblock = qScopeGuard([&] {
            gate.release();
            pool->waitForDone();
            pool->setMaxThreadCount(threads);
        });
        save->click();
        QVERIFY(dialog());
        const auto *pngCompression = named<QSpinBox>(*dialog(), "pngCompression"_L1);
        QVERIFY(pngCompression->isVisible());
        auto *format = named<QComboBox>(*dialog(), "exportFormat"_L1);
        format->setCurrentText(u"JPEG"_s);
        auto *quality = named<QSpinBox>(*dialog(), "jpegQuality"_L1);
        QVERIFY(quality->isVisible() && !pngCompression->isVisible());
        QCOMPARE(quality->value(), 95);
        quality->setValue(83);
        QVERIFY(named<QLabel>(*dialog(), "exportNotice"_L1)->text().contains(u"16 to 8"_s));
        name(dialog(), u"cancelled"_s);
        accept(dialog());
        QCOMPARE(progress->accessibleName(), u"Export progress"_s);
        QVERIFY(progress->isEnabled() && cancel->isEnabled() && !save->isEnabled());
        cancel->click();
        QCOMPARE(status->text(), u"Cancelling export…"_s);
        gate.release();
        QTRY_COMPARE_WITH_TIMEOUT(status->text(), u"Export cancelled."_s, WaitMs);
        pool->waitForDone();
        QVERIFY(!QFileInfo::exists(output.filePath(u"cancelled.jpg"_s)));
        QCOMPARE(result->page(), page);
        QCOMPARE(tabs->tabText(1), u"Scan result (saved)"_s);

        const auto temporaryFolder = output.filePath(u"temporary"_s);
        QVERIFY(QDir().mkdir(temporaryFolder));
        pool->start([&] { gate.acquire(); });
        save->click();
        QVERIFY(dialog());
        folder(dialog(), temporaryFolder);
        accept(dialog());
        QVERIFY(QDir().rmdir(temporaryFolder));
        gate.release();
        QTRY_VERIFY_WITH_TIMEOUT(status->text().startsWith(u"The destination could not be written."_s), WaitMs);
        QCOMPARE(result->page(), page);
        QCOMPARE(tabs->tabText(1), u"Scan result (saved)"_s);

        QTranslator translator;
        QVERIFY(translator.load(QStringLiteral(GUI_TRANSLATION)));
        qApp->installTranslator(&translator);
        const auto removeTranslator = qScopeGuard([&] { qApp->removeTranslator(&translator); });
        save->click();
        QVERIFY(dialog());
        QCOMPARE(dialog()->windowTitle(), u"Scan speichern"_s);
        QCOMPARE(named<QComboBox>(*dialog(), "exportFormat"_L1)->currentText(), u"JPEG"_s);
        QCOMPARE(named<QSpinBox>(*dialog(), "jpegQuality"_L1)->value(), 83);
        QVERIFY(named<QLabel>(*dialog(), "exportNotice"_L1)->text().contains(u"von 16 auf 8 Bit"_s));
        dialog()->reject();
        QVERIFY(save->isEnabled());
        QVERIFY(!confirmation(window));
        window.close();
        QTRY_VERIFY_WITH_TIMEOUT(!window.isVisible(), WaitMs);
    }

    void previewAndPhysicalArea()
    {
        const Env preload("LD_PRELOAD", CAPTURE_FIXTURE);
        const Env paced("NANOSCAN_CAPTURE_FIXTURE", "virtual-area-paced");
        remember(u"test:0"_s);
        MainWindow window(nullptr, options());
        window.resize(1150, 780);
        window.show();
        auto *scan = button(window, "startScan"_L1);
        auto *start = button(window, "startPreview"_L1);
        auto *cancel = button(window, "cancelScan"_L1);
        auto *tabs = named<QTabWidget>(window, "scanViews"_L1);
        auto *preview = qobject_cast<ScanView *>(tabs->widget(0));
        auto *result = resultView(window);
        auto *canvas = preview->findChild<ImageCanvas *>();
        const auto *status = named<QLabel>(window, "scanStatus"_L1);
        QTRY_VERIFY_WITH_TIMEOUT(start->isEnabled(), WaitMs);
        QCOMPARE(named<QDoubleSpinBox>(window, "preview-resolution"_L1)->value(), 100);
        QCOMPARE(named<QDoubleSpinBox>(window, "safetyMargin"_L1)->value(), 1);
        auto *width = named<QDoubleSpinBox>(*preview, "areaWidth"_L1);
        auto *height = named<QDoubleSpinBox>(*preview, "areaHeight"_L1);
        auto *x = named<QDoubleSpinBox>(*preview, "areaX"_L1);
        auto *y = named<QDoubleSpinBox>(*preview, "areaY"_L1);
        QVERIFY(width->isEnabled());
        width->setValue(12.4);
        height->setValue(13.6);
        x->setValue(0.25);
        y->setValue(3.2);
        const auto requested = preview->selection();
        scan->click();
        QTRY_VERIFY_WITH_TIMEOUT(result->page(), WaitMs);
        QCOMPARE(result->page()->image().geometry.xDpi, std::optional(50.0));
        QCOMPARE(ScanGeometry::millimeters(result->page()->image().geometry), QRectF(0, 2, 14, 16));
        QVERIFY(status->text().contains("reduced the requested safety margin"_L1));
        QVERIFY(!preview->page());
        QCOMPARE(preview->selection(), requested);

        start->click();
        QTRY_VERIFY_WITH_TIMEOUT(preview->page() || start->isEnabled(), 10000);
        QVERIFY2(preview->page(), qPrintable(status->text()));
        const auto originalPreview = preview->page();
        const auto originalResult = result->page();
        QCOMPARE(tabs->currentWidget(), preview);
        QCOMPARE(preview->selection(), requested);
        QCOMPARE(preview->page()->image().geometry.xDpi, std::optional(100.0));
        QCOMPARE(canvas->physicalRaster().topLeft(), QPointF(0, 0));
        QVERIFY(std::abs(canvas->physicalRaster().width() - 200) < 0.26);
        QVERIFY(std::abs(canvas->physicalRaster().height() - 200) < 0.26);
        QCOMPARE(result->page(), originalResult);

        const auto near = canvas->viewportPoint({50, 45}).toPoint();
        const auto far = canvas->viewportPoint({100, 91}).toPoint();
        QTest::mousePress(canvas->viewport(), Qt::LeftButton, Qt::NoModifier, near);
        QTest::mouseMove(canvas->viewport(), far);
        QTest::mouseRelease(canvas->viewport(), Qt::LeftButton, Qt::NoModifier, far);
        QVERIFY(std::abs(x->value() - 50) < 1);
        QVERIFY(std::abs(y->value() - 45) < 1);
        QVERIFY(std::abs(width->value() - 50) < 1);
        QVERIFY(std::abs(height->value() - 46) < 1);
        const auto drawn = preview->selection();
        QTest::keyClick(canvas, Qt::Key_Right);
        QVERIFY(std::abs(preview->selection().x() - drawn.x() - 0.1) < 1e-8);
        const auto edited = preview->selection();
        canvas->setZoomPercent(270);
        window.resize(960, 680);
        QCOMPARE(preview->selection(), edited);
        canvas->fitToView();

        named<QToolButton>(window, "advancedSettings"_L1)->click();
        QCOMPARE(named<QLineEdit>(window, "option-resolution"_L1)->text().toDouble(), 50);
        QCOMPARE(named<QLineEdit>(window, "option-br-x"_L1)->text().toDouble(), 30);
        auto *previewDpi = named<QDoubleSpinBox>(window, "preview-resolution"_L1);
        enter(previewDpi->findChild<QLineEdit *>(), u"75"_s);
        start->click();
        QTRY_COMPARE_WITH_TIMEOUT(status->text(), u"Scanning…"_s, WaitMs);
        QVERIFY(cancel->isEnabled());
        cancel->click();
        QTRY_COMPARE_WITH_TIMEOUT(status->text(), u"Scan cancelled."_s, WaitMs);
        QCOMPARE(preview->page(), originalPreview);
        QCOMPARE(preview->selection(), edited);
        QCOMPARE(result->page(), originalResult);
        QCOMPARE(named<QLineEdit>(window, "option-resolution"_L1)->text().toDouble(), 50);
        QCOMPARE(named<QLineEdit>(window, "option-br-x"_L1)->text().toDouble(), 30);
        QCOMPARE(named<QDoubleSpinBox>(window, "preview-resolution"_L1)->value(), 75);

        auto *readError = named<QComboBox>(window, "option-read-return-value"_L1);
        activate(readError, choiceFor(readError, u"SANE_STATUS_JAMMED"_s));
        QTRY_VERIFY_WITH_TIMEOUT(start->isEnabled(), WaitMs);
        start->click();
        QTRY_COMPARE_WITH_TIMEOUT(status->text(), u"The scanner could not finish the scan."_s, WaitMs);
        QCOMPARE(preview->page(), originalPreview);
        QCOMPARE(preview->selection(), edited);
        QCOMPARE(named<QLineEdit>(window, "option-resolution"_L1)->text().toDouble(), 50);
        QCOMPARE(named<QLineEdit>(window, "option-br-x"_L1)->text().toDouble(), 30);
        readError = named<QComboBox>(window, "option-read-return-value"_L1);
        activate(readError, choiceFor(readError, u"Default"_s));
        QTRY_VERIFY_WITH_TIMEOUT(scan->isEnabled(), WaitMs);
        scan->click();
        QTRY_VERIFY_WITH_TIMEOUT(confirmation(window), WaitMs);
        decide(confirmation(window), true);
        QCOMPARE(tabs->currentWidget(), result);
        QCOMPARE(preview->page(), originalPreview);
        QCOMPARE(preview->selection(), edited);
        QCOMPARE(result->page()->image().geometry.xDpi, std::optional(50.0));
        QVERIFY(ScanGeometry::covers(ScanGeometry::millimeters(result->page()->image().geometry), edited));
        tabs->setCurrentWidget(preview);
        QCOMPARE(preview->page(), originalPreview);

        auto *source = named<QComboBox>(window, "option-source"_L1);
        activate(source, choiceFor(source, u"Automatic Document Feeder"_s));
        QTRY_VERIFY_WITH_TIMEOUT(!preview->selectionCurrent(), WaitMs);
        QVERIFY(!start->isEnabled() && !scan->isEnabled());
        QVERIFY(!canvas->physicalRaster().isValid());
        QCOMPARE(preview->page(), originalPreview);
        QCOMPARE(preview->selection(), edited);
        QVERIFY(!window.close());
        QTRY_VERIFY(confirmation(window));
        decide(confirmation(window), true);
        QTRY_VERIFY_WITH_TIMEOUT(!window.isVisible(), WaitMs);
    }

    void limitedCoverage_data()
    {
        QTest::addColumn<bool>("largerAvailable");
        QTest::newRow("larger-area") << true;
        QTest::newRow("selection-uncovered") << false;
    }

    void limitedCoverage()
    {
        QFETCH(bool, largerAvailable);
        const Env preload("LD_PRELOAD", CAPTURE_FIXTURE);
        const Env scenario("NANOSCAN_CAPTURE_FIXTURE", largerAvailable ? "virtual-area-larger" : "virtual-area-uncovered");
        remember(u"test:0"_s);
        MainWindow window(nullptr, options());
        window.show();
        auto *scan = button(window, "startScan"_L1);
        QTRY_VERIFY_WITH_TIMEOUT(scan->isEnabled(), WaitMs);
        auto *preview = qobject_cast<ScanView *>(named<QTabWidget>(window, "scanViews"_L1)->widget(0));
        named<QDoubleSpinBox>(*preview, "areaWidth"_L1)->setValue(60);
        named<QDoubleSpinBox>(*preview, "areaHeight"_L1)->setValue(15);
        named<QCheckBox>(window, "marginEnabled"_L1)->setChecked(false);
        scan->click();
        if (!largerAvailable) {
            const auto *status = named<QLabel>(window, "scanStatus"_L1);
            QTRY_VERIFY_WITH_TIMEOUT(status->text().contains("cannot cover the selection"_L1), WaitMs);
            QVERIFY(!confirmation(window) && !resultView(window)->page());
            QCOMPARE(preview->selection(), QRectF(0, 0, 60, 15));
            window.close();
            QTRY_VERIFY_WITH_TIMEOUT(!window.isVisible(), WaitMs);
            return;
        }
        QTRY_VERIFY_WITH_TIMEOUT(confirmation(window), WaitMs);
        decide(confirmation(window), false);
        QTRY_VERIFY_WITH_TIMEOUT(scan->isEnabled(), WaitMs);
        QVERIFY(!resultView(window)->page());
        scan->click();
        QTRY_VERIFY_WITH_TIMEOUT(confirmation(window), WaitMs);
        decide(confirmation(window), true);
        QTRY_VERIFY_WITH_TIMEOUT(resultView(window)->page(), 10000);
        const auto accepted = ScanGeometry::millimeters(resultView(window)->page()->image().geometry);
        QCOMPARE(accepted, QRectF(0, 0, 200, 200));
        QCOMPARE(preview->selection(), QRectF(0, 0, 60, 15));
        QVERIFY(!window.close());
        QTRY_VERIFY(confirmation(window));
        decide(confirmation(window), true);
        QTRY_VERIFY_WITH_TIMEOUT(!window.isVisible(), WaitMs);
    }

    void unmappedPreviewOffersFullScan()
    {
        const Env preload("LD_PRELOAD", CAPTURE_FIXTURE);
        const Env scenario("NANOSCAN_CAPTURE_FIXTURE", "virtual-area-unmapped");
        remember(u"test:0"_s);
        MainWindow window(nullptr, options());
        window.show();
        auto *preview = qobject_cast<ScanView *>(named<QTabWidget>(window, "scanViews"_L1)->widget(0));
        auto *start = button(window, "startPreview"_L1);
        auto *scan = button(window, "startScan"_L1);
        QTRY_VERIFY_WITH_TIMEOUT(start->isEnabled(), WaitMs);
        start->click();
        QTRY_VERIFY_WITH_TIMEOUT(preview->page(), WaitMs);
        QCOMPARE(preview->page()->image().geometry.xDpi, std::optional(100.0));
        QVERIFY(!preview->findChild<ImageCanvas *>()->physicalRaster().isValid());
        QVERIFY(!named<QDoubleSpinBox>(*preview, "areaWidth"_L1)->isEnabled());

        scan->click();
        QTRY_VERIFY(confirmation(window));
        QVERIFY(confirmation(window)->text().contains("longer"_L1));
        QVERIFY(confirmation(window)->text().contains("more data"_L1));
        decide(confirmation(window), true);
        const auto *status = named<QLabel>(window, "scanStatus"_L1);
        QTRY_VERIFY_WITH_TIMEOUT(resultView(window)->page() || scan->isEnabled(), WaitMs);
        QVERIFY2(resultView(window)->page(), qPrintable(status->text()));
        const auto &image = resultView(window)->page()->image();
        QCOMPARE(image.geometry.xDpi, std::optional(50.0));
        QCOMPARE(ScanGeometry::millimeters(image.geometry), QRectF(0, 0, 200, 200));
        QVERIFY(!window.close());
        QTRY_VERIFY(confirmation(window));
        decide(confirmation(window), true);
        QTRY_VERIFY_WITH_TIMEOUT(!window.isVisible(), WaitMs);
    }

    void restorationFailureShowsActualDpi()
    {
        const Env preload("LD_PRELOAD", CAPTURE_FIXTURE);
        const Env scenario("NANOSCAN_CAPTURE_FIXTURE", "virtual-area-restore-failure");
        remember(u"test:0"_s);
        MainWindow window(nullptr, options());
        window.show();
        auto *preview = qobject_cast<ScanView *>(named<QTabWidget>(window, "scanViews"_L1)->widget(0));
        auto *start = button(window, "startPreview"_L1);
        QTRY_VERIFY_WITH_TIMEOUT(start->isEnabled(), WaitMs);
        start->click();
        const auto *status = named<QLabel>(window, "scanStatus"_L1);
        QTRY_VERIFY_WITH_TIMEOUT(status->text().contains("could not be restored"_L1), 10000);
        QVERIFY(preview->page());
        QCOMPARE(preview->page()->image().geometry.xDpi, std::optional(100.0));
        QVERIFY(!named<QDoubleSpinBox>(*preview, "areaWidth"_L1)->isEnabled());
        QVERIFY(status->text().contains("resolution"_L1));
        QCOMPARE(named<QLineEdit>(window, "option-resolution"_L1)->text().toDouble(), 100);
        named<QToolButton>(window, "advancedSettings"_L1)->click();
        QCOMPARE(named<QLineEdit>(window, "option-br-x"_L1)->text().toDouble(), 30);
        window.close();
        QTRY_VERIFY_WITH_TIMEOUT(!window.isVisible(), WaitMs);
    }

    void blockedConnectionAndRetry()
    {
        remember(u"test:0"_s);
        auto configured = options();
        configured.connectionTimeoutMs = 700;
        MainWindow window(nullptr, configured);
        {
            const Env preload("LD_PRELOAD", SANE_FIXTURE);
            const Env blocked("NANOSCAN_SANE_FIXTURE", "block-open");
            window.show();
            QVERIFY(QTest::qWaitForWindowExposed(&window));
            const auto *connection = named<QLabel>(window, "connectionStatus"_L1);
            QTRY_COMPARE_WITH_TIMEOUT(connection->text(), u"Connecting…"_s, WaitMs);
            auto *tabs = named<QTabWidget>(window, "scanViews"_L1);
            tabs->setCurrentIndex(1);
            QCOMPARE(tabs->currentIndex(), 1);
            QVERIFY(!button(window, "startScan"_L1)->isEnabled());
            QTRY_COMPARE_WITH_TIMEOUT(connection->text(), u"Connection failed"_s, WaitMs);
        }
        const Env preload("LD_PRELOAD", CAPTURE_FIXTURE);
        const Env direct("NANOSCAN_CAPTURE_FIXTURE", "direct-only");
        button(window, "manageScanners"_L1)->click();
        auto *dialog = named<QDialog>(window, "scannerDialog"_L1);
        QTRY_VERIFY_WITH_TIMEOUT(button(*dialog, "reconnectScanner"_L1)->isEnabled(), WaitMs);
        button(*dialog, "reconnectScanner"_L1)->click();
        QTRY_VERIFY_WITH_TIMEOUT(button(window, "startScan"_L1)->isEnabled(), WaitMs);
        dialog->reject();
        window.close();
        QTRY_VERIFY_WITH_TIMEOUT(!window.isVisible(), WaitMs);
    }

    void localizedInterface()
    {
        {
            MainWindow english(nullptr, options());
            QCOMPARE(button(english, "manageScanners"_L1)->text(), u"Manage scanners"_s);
            QCOMPARE(named<QLabel>(english, "scanStatus"_L1)->text(), u"Use Manage scanners to add your first scanner."_s);
        }
        QTranslator german;
        QVERIFY(german.load(QStringLiteral(GUI_TRANSLATION)));
        qApp->installTranslator(&german);
        {
            MainWindow window(nullptr, options());
            QCOMPARE(button(window, "manageScanners"_L1)->text(), u"Scanner verwalten"_s);
            QCOMPARE(named<QLabel>(window, "scanStatus"_L1)->text(),
                     u"Füge über „Scanner verwalten“ deinen ersten Scanner hinzu."_s);
            const auto *diagnostics = named<QAction>(window, "toggleDiagnostics"_L1);
            QVERIFY(diagnostics);
            QCOMPARE(diagnostics->text(), u"Histogramm"_s);
            QCOMPARE(diagnostics->toolTip(), u"Histogramm und Clipping-Prozentwerte ein- oder ausblenden."_s);
            window.show();
            button(window, "manageScanners"_L1)->click();
            const auto *dialog = named<QDialog>(window, "scannerDialog"_L1);
            QCOMPARE(button(*dialog, "searchScanners"_L1)->text(), u"&Suchen"_s);
        }
        remember(u"test:0"_s);
        {
            MainWindow window(nullptr, options());
            window.resize(1600, 800);
            window.show();
            auto *scan = button(window, "startScan"_L1);
            QTRY_VERIFY_WITH_TIMEOUT(scan->isEnabled(), WaitMs);
            named<QToolButton>(window, "advancedSettings"_L1)->click();
            auto *geometry = named<QLineEdit>(window, "option-tl-x"_L1);
            QVERIFY(geometry);
            QCOMPARE(geometry->accessibleName(), u"Linke Kante"_s);
            const auto *backend = named<QLineEdit>(window, "option-int-inexact"_L1);
            QVERIFY(backend && backend->accessibleName().contains("inexact"_L1, Qt::CaseInsensitive));
            const auto *status = named<QLabel>(window, "scanStatus"_L1);
            QTRY_VERIFY(status->width() >= status->fontMetrics().horizontalAdvance(status->text()));
            window.close();
            QTRY_VERIFY_WITH_TIMEOUT(!window.isVisible(), WaitMs);
        }
        qApp->removeTranslator(&german);
    }

    void physicalScanner()
    {
        if (!qEnvironmentVariableIsSet("NANOSCAN_GUI_PHYSICAL"))
            QSKIP("Run explicitly with NANOSCAN_GUI_PHYSICAL=1 to scan a physical flatbed.");
        MainWindow window(nullptr, options());
        window.show();
        button(window, "manageScanners"_L1)->click();
        auto *dialog = named<QDialog>(window, "scannerDialog"_L1);
        auto *found = named<QListWidget>(*dialog, "discoveredScanners"_L1);
        auto *search = button(*dialog, "searchScanners"_L1);
        search->click();
        QTRY_VERIFY_WITH_TIMEOUT(search->isEnabled(), 35000);
        for (int i = 0; i < found->count(); ++i) {
            if (!found->item(i)->data(Qt::UserRole).toString().startsWith("test:"_L1)) {
                found->setCurrentRow(i);
                break;
            }
        }
        if (!found->currentItem())
            QSKIP("No physical scanner was found.");
        button(*dialog, "addScanner"_L1)->click();
        auto *scan = button(window, "startScan"_L1);
        QTRY_VERIFY_WITH_TIMEOUT(scan->isEnabled(), 47000);
        dialog->reject();

        if (auto *source = named<QComboBox>(window, "option-source"_L1)) {
            int flatbed = -1;
            for (int i = 0; i < source->count(); ++i) {
                const auto name = source->itemData(i).value<QJsonValue>().toString();
                if (name.contains("flatbed"_L1, Qt::CaseInsensitive) || name.contains("platen"_L1, Qt::CaseInsensitive)
                    || name.contains("document table"_L1, Qt::CaseInsensitive)) {
                    flatbed = i;
                    break;
                }
            }
            if (flatbed < 0)
                QSKIP("The connected scanner did not advertise a flatbed source.");
            if (source->currentIndex() != flatbed) {
                QVERIFY(source->isEnabled());
                const auto target = source->itemData(flatbed);
                activate(source, flatbed);
                QTRY_VERIFY_WITH_TIMEOUT(scan->isEnabled(), 17000);
                QCOMPARE(named<QComboBox>(window, "option-source"_L1)->currentData(), target);
            }
        }

        named<QToolButton>(window, "advancedSettings"_L1)->click();
        for (const auto &[near, far] : {std::pair{"option-tl-x"_L1, "option-br-x"_L1},
                                       std::pair{"option-tl-y"_L1, "option-br-y"_L1}}) {
            auto *end = named<QLineEdit>(window, far);
            const auto *start = named<QLineEdit>(window, near);
            if (!end || !start || end->isReadOnly() || end->parentWidget()->findChildren<QLabel *>().size() != 1
                || end->parentWidget()->findChild<QLabel *>()->text() != "mm"_L1)
                continue;
            bool startOk = false, endOk = false;
            const double lower = start->text().toDouble(&startOk);
            const double upper = end->text().toDouble(&endOk);
            if (startOk && endOk && upper - lower > 30) {
                enter(end, QString::number(std::ceil(lower + 30)));
                QTRY_VERIFY_WITH_TIMEOUT(scan->isEnabled(), 17000);
            }
        }
        scan->click();
        QTRY_VERIFY_WITH_TIMEOUT(resultView(window)->page(), 45000);
        QVERIFY(named<QLabel>(*resultView(window), "scanMetadata"_L1)->isVisible());
        button(window, "discardResult"_L1)->click();
        QTRY_VERIFY(confirmation(window));
        decide(confirmation(window), true);
        QVERIFY(!resultView(window)->page());
        window.close();
        QTRY_VERIFY_WITH_TIMEOUT(!window.isVisible(), WaitMs);
        qInfo("Physical scanner discovery, connection, validated capture, and discard passed.");
    }

    void physicalPreviewArea()
    {
        const auto device = qEnvironmentVariable("NANOSCAN_PHYSICAL_DEVICE");
        if (!qEnvironmentVariableIsSet("NANOSCAN_GUI_PHYSICAL") || device.isEmpty())
            QSKIP("Set NANOSCAN_GUI_PHYSICAL and a local flatbed identifier to run the physical preview check.");
        remember(device);
        MainWindow window(nullptr, options());
        window.resize(1150, 780);
        window.show();
        auto *scan = button(window, "startScan"_L1);
        auto *start = button(window, "startPreview"_L1);
        auto *tabs = named<QTabWidget>(window, "scanViews"_L1);
        auto *preview = qobject_cast<ScanView *>(tabs->widget(0));
        auto *result = resultView(window);
        QTRY_VERIFY_WITH_TIMEOUT(scan->isEnabled(), 47000);
        if (auto *source = named<QComboBox>(window, "option-source"_L1); source && !start->isEnabled()) {
            int flatbed = -1;
            for (int i = 0; i < source->count(); ++i) {
                const QJsonObject descriptor{{"name"_L1, "source"_L1},
                                               {"value"_L1, source->itemData(i).value<QJsonValue>()}};
                if (ScanGeometry::flatbed(QJsonObject{{"options"_L1, QJsonArray{descriptor}}})) {
                    flatbed = i;
                    break;
                }
            }
            QVERIFY(flatbed >= 0);
            activate(source, flatbed);
        }
        QTRY_VERIFY_WITH_TIMEOUT(start->isEnabled(), 17000);
        auto *resolution = named<QComboBox>(window, "option-resolution"_L1);
        QVERIFY(resolution);
        int target = -1;
        for (int i = 0; i < resolution->count(); ++i)
            if (resolution->itemData(i).value<QJsonValue>().toInteger() == 1200)
                target = i;
        QVERIFY(target >= 0);
        activate(resolution, target);
        QTRY_VERIFY_WITH_TIMEOUT(start->isEnabled(), 17000);
        QCOMPARE(named<QComboBox>(window, "option-resolution"_L1)->currentData().value<QJsonValue>().toInteger(), 1200);
        start->click();
        const auto *status = named<QLabel>(window, "scanStatus"_L1);
        QTRY_VERIFY_WITH_TIMEOUT(preview->page() || start->isEnabled(), 55000);
        QVERIFY2(preview->page(), qPrintable(status->text()));
        QCOMPARE(tabs->currentWidget(), preview);
        auto *canvas = preview->findChild<ImageCanvas *>();
        QVERIFY2(canvas->physicalRaster().isValid(), qPrintable(status->text()));
        const auto originalPreview = preview->page();
        QCOMPARE(originalPreview->image().geometry.xDpi, std::optional(100.0));
        QVERIFY2(!status->text().contains("could not be restored"_L1), qPrintable(status->text()));
        QCOMPARE(named<QComboBox>(window, "option-resolution"_L1)->currentData().value<QJsonValue>().toInteger(), 1200);

        const auto near = canvas->viewportPoint(canvas->physicalRaster().topLeft() + QPointF(12, 19)).toPoint();
        const auto far = canvas->viewportPoint(canvas->physicalRaster().topLeft() + QPointF(41, 46)).toPoint();
        QTest::mousePress(canvas->viewport(), Qt::LeftButton, Qt::NoModifier, near);
        QTest::mouseMove(canvas->viewport(), far);
        QTest::mouseRelease(canvas->viewport(), Qt::LeftButton, Qt::NoModifier, far);
        QVERIFY(preview->selection().isValid());
        named<QDoubleSpinBox>(*preview, "areaWidth"_L1)->setValue(27.1);
        named<QDoubleSpinBox>(*preview, "areaHeight"_L1)->setValue(25.6);
        const auto selected = preview->selection();
        QVERIFY(selected.isValid());
        scan->click();
        QTRY_VERIFY_WITH_TIMEOUT(result->page() || scan->isEnabled() || confirmation(window), 55000);
        if (confirmation(window))
            QFAIL("The hardware needed a larger scan area for the test selection.");
        QVERIFY2(result->page(), qPrintable(status->text()));
        QCOMPARE(preview->page(), originalPreview);
        QCOMPARE(preview->selection(), selected);
        const auto &image = result->page()->image();
        QCOMPARE(image.geometry.xDpi, std::optional(1200.0));
        QCOMPARE(image.geometry.yDpi, std::optional(1200.0));
        QVERIFY(ScanGeometry::covers(ScanGeometry::mapRaster(image).area, selected));
        QCOMPARE(named<QComboBox>(window, "option-resolution"_L1)->currentData().value<QJsonValue>().toInteger(), 1200);
        QVERIFY2(!status->text().contains("could not be restored"_L1), qPrintable(status->text()));
        QCOMPARE(tabs->currentWidget(), result);
        QVERIFY(!window.close());
        QTRY_VERIFY(confirmation(window));
        decide(confirmation(window), true);
        QTRY_VERIFY_WITH_TIMEOUT(!window.isVisible(), WaitMs);
    }

private:
    QTemporaryDir m_settings{QDir::currentPath() + "/gui-flow-XXXXXX"_L1};
    std::unique_ptr<Env> m_cache;
    std::unique_ptr<Env> m_sane;
};

QTEST_MAIN(TestScannerWindow)
#include "test-scanner-window.moc"

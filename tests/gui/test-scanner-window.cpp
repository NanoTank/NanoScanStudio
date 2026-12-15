// SPDX-License-Identifier: GPL-3.0-or-later
#include "mainwindow.h"
#include "imagecanvas.h"
#include "scanview.h"
#include "scangeometry.h"

#include <QAction>
#include <QCheckBox>
#include <QColorSpace>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDirIterator>
#include <QFileDialog>
#include <QFrame>
#include <QGroupBox>
#include <QInputDialog>
#include <QLabel>
#include <QJsonArray>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QProcess>
#include <QProgressBar>
#include <QPushButton>
#include <QSettings>
#include <QDoubleSpinBox>
#include <QSemaphore>
#include <QSpinBox>
#include <QStandardPaths>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QThreadPool>
#include <QToolButton>
#include <QTranslator>
#include <QtTest>

#include <algorithm>

#include <fcntl.h>
#include <sys/stat.h>
#include <tiffio.h>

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

QDialog *openSettings(const MainWindow &window)
{
    button(window, "applicationSettings"_L1)->click();
    for (auto *dialog : window.findChildren<QDialog *>(u"applicationSettingsDialog"_s))
        if (dialog->isVisible())
            return dialog;
    return nullptr;
}

std::optional<double> previewDpi(const MainWindow &window)
{
    auto *dialog = openSettings(window);
    if (!dialog)
        return {};
    const auto *field = named<QDoubleSpinBox>(*dialog, "preview-resolution"_L1);
    const auto value = field ? std::optional(field->value()) : std::nullopt;
    dialog->reject();
    return value;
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

    void multiScanEligibility()
    {
        const Env preload("LD_PRELOAD", CAPTURE_FIXTURE);
        const Env scenario("NANOSCAN_CAPTURE_FIXTURE", "multiscan-modes");
        remember(u"test:0"_s);
        MainWindow window(nullptr, options());
        window.show();
        const auto passes = [&] { return named<QComboBox>(window, "scanPasses"_L1); };
        const auto mode = [&] { return named<QComboBox>(window, "option-mode"_L1); };
        QTRY_VERIFY_WITH_TIMEOUT(passes() && passes()->isEnabled(), WaitMs);
        activate(passes(), passes()->findData(5));
        activate(mode(), choiceFor(mode(), u"Gray (Error Diffusion)"_s));
        QTRY_VERIFY_WITH_TIMEOUT(mode()->isEnabled() && !passes()->isEnabled(), WaitMs);
        QCOMPARE(passes()->currentData().toInt(), 1);
        activate(mode(), choiceFor(mode(), u"Gray"_s));
        QTRY_VERIFY_WITH_TIMEOUT(passes()->isEnabled(), WaitMs);

        auto *depth = named<QComboBox>(window, "option-depth"_L1);
        QVERIFY(depth);
        int oneBit = 0;
        while (oneBit < depth->count() && depth->itemData(oneBit).value<QJsonValue>().toInt() != 1)
            ++oneBit;
        QVERIFY(oneBit < depth->count());
        activate(depth, oneBit);
        QTRY_VERIFY_WITH_TIMEOUT(mode()->isEnabled() && !passes()->isEnabled(), WaitMs);
        QCOMPARE(passes()->currentData().toInt(), 1);
        depth = named<QComboBox>(window, "option-depth"_L1);
        int eightBit = 0;
        while (eightBit < depth->count() && depth->itemData(eightBit).value<QJsonValue>().toInt() != 8)
            ++eightBit;
        QVERIFY(eightBit < depth->count());
        activate(depth, eightBit);
        QTRY_VERIFY_WITH_TIMEOUT(passes()->isEnabled(), WaitMs);

        auto *source = named<QComboBox>(window, "option-source"_L1);
        QVERIFY(source);
        const int adf = choiceFor(source, u"Automatic Document Feeder"_s);
        QVERIFY(adf >= 0);
        activate(source, adf);
        QTRY_VERIFY_WITH_TIMEOUT(mode()->isEnabled() && !passes()->isEnabled(), WaitMs);
        QCOMPARE(passes()->currentData().toInt(), 1);
        window.close();
        QTRY_VERIFY_WITH_TIMEOUT(!window.isVisible(), WaitMs);
    }

    void multiScanWorkflow_data()
    {
        QTest::addColumn<int>("passes");
        QTest::newRow("three-with-exclusion") << 3;
        QTest::newRow("five-with-area-correction-and-pdf") << 5;
    }

    void multiScanWorkflow()
    {
        QFETCH(int, passes);
        const Env preload("LD_PRELOAD", CAPTURE_FIXTURE);
        const Env scenario("NANOSCAN_CAPTURE_FIXTURE", passes == 3 ? "multiscan-reject" : "virtual-area-multiscan");
        QTemporaryDir cache(m_settings.filePath(u"multi-workflow-XXXXXX"_s));
        QVERIFY(cache.isValid());
        const Env localCache("XDG_CACHE_HOME", QFile::encodeName(cache.path()));
        const auto captures = [&] { return QFileInfo(cache.filePath(u"multiscan-captures"_s)).size(); };
        remember(u"test:0"_s);
        MainWindow window(nullptr, options());
        window.show();
        auto *scan = button(window, "startScan"_L1);
        auto *status = named<QLabel>(window, "scanStatus"_L1);
        auto *progress = named<QProgressBar>(window, "scanProgress"_L1);
        auto *view = resultView(window);
        auto *preview = qobject_cast<ScanView *>(named<QTabWidget>(window, "scanViews"_L1)->widget(0));
        const auto selector = [&] { return named<QComboBox>(window, "scanPasses"_L1); };
        QTRY_VERIFY_WITH_TIMEOUT(scan->isEnabled() && selector()->isEnabled(), WaitMs);
        QCOMPARE(selector()->currentData().toInt(), 1);
        QCOMPARE(selector()->count(), 3);
        enter(named<QLineEdit>(window, "option-resolution"_L1), u"300"_s);
        QTRY_VERIFY_WITH_TIMEOUT(scan->isEnabled() && named<QLineEdit>(window, "option-resolution"_L1)
                                 && named<QLineEdit>(window, "option-resolution"_L1)->text() == "300"_L1, WaitMs);
        if (passes == 3) {
            auto *depth = named<QComboBox>(window, "option-depth"_L1);
            int eightBit = 0;
            while (eightBit < depth->count() && depth->itemData(eightBit).value<QJsonValue>().toInt() != 8)
                ++eightBit;
            QVERIFY(eightBit < depth->count());
            activate(depth, eightBit);
            QTRY_VERIFY_WITH_TIMEOUT(scan->isEnabled(), WaitMs);
        } else {
            const QRectF target(0, 0, 49.01, 41.99);
            QVERIFY(preview->restoreProfileArea(target));
            named<QAction>(*view, "togglePdfPages"_L1)->trigger();
        }
        activate(selector(), selector()->findData(passes));

        SavePreferences previous;
        previous.folder = cache.path();
        previous.options.format = ImageExport::Format::Jpeg;
        previous.options.depth = ImageExport::Depth::EightBit;
        previous.pdfJpeg = true;
        setSavePreferences(previous);

        QSet<QString> stages;
        int maximumProgress = 0;
        QTimer observer;
        connect(&observer, &QTimer::timeout, &window, [&] {
            const auto stage = status->text();
            for (int i = 1; i <= passes; ++i) {
                if (stage.startsWith(u"Scan %1 of %2…"_s.arg(i).arg(passes)))
                    stages.insert(QString::number(i));
            }
            if (stage.startsWith("Aligning the scans"_L1))
                stages.insert(u"align"_s);
            if (stage.startsWith("Merging the multi-scan"_L1))
                stages.insert(u"merge"_s);
            maximumProgress = qMax(maximumProgress, progress->value());
        });
        observer.start(5);
        scan->click();
        QVERIFY(!scan->isEnabled() && !selector()->isEnabled());
        QTRY_VERIFY_WITH_TIMEOUT(view->page() || confirmation(window), WaitMs);
        observer.stop();
        QVERIFY2(view->page(), qPrintable(status->text()));
        QVERIFY(!confirmation(window));
        QCOMPARE(captures(), qint64(passes == 3 ? 3 : 6));
        for (int i = 1; i <= passes; ++i)
            QVERIFY(stages.contains(QString::number(i)));
        QVERIFY(stages.contains(u"align"_s));
        if (passes == 5)
            QVERIFY(stages.contains(u"merge"_s));
        QVERIFY(maximumProgress >= 700);
        const auto page = view->page();
        QVERIFY(page->multiSampling());
        QCOMPARE(page->multiSampling()->requestedPasses, passes);
        QCOMPARE(page->multiSampling()->usedPasses, passes == 3 ? 2 : 5);
        QCOMPARE(page->multiSampling()->scannerDepth, 8);
        QCOMPARE(page->image().frames.front().depth, 16);
        QCOMPARE(page->image().geometry.xDpi, std::optional(300.0));
        QCOMPARE(status->text(), u"Multi-scan complete — %1 of %2 scans used."_s.arg(passes == 3 ? 2 : 5).arg(passes));
        QVERIFY(named<QLabel>(*view, "scanMetadata"_L1)->text().contains(u"Result precision 16 bit per channel"_s));
        if (passes == 5) {
            QCOMPARE(named<QListWidget>(*view, "pdfPageList"_L1)->count(), 1);
            named<QToolButton>(window, "advancedSettings"_L1)->click();
            const auto *edge = named<QLineEdit>(window, "option-br-x"_L1);
            QVERIFY(edge);
            QCOMPARE(edge->text(), u"30"_s);
        }

        button(window, "saveResult"_L1)->click();
        auto *dialog = named<SaveDialog>(window, "saveScanDialog"_L1);
        QVERIFY(dialog && dialog->isVisible());
        const auto *format = named<QComboBox>(*dialog, "exportFormat"_L1);
        if (passes == 3) {
            QCOMPARE(format->currentText(), u"PNG"_s);
            auto *depth = named<QComboBox>(*dialog, "exportDepth"_L1);
            QCOMPARE(depth->currentText(), u"Result precision (16 bit per channel)"_s);
            QVERIFY(depth->findData(int(ImageExport::Depth::EightBit)) >= 0);
        } else {
            QCOMPARE(format->currentText(), u"PDF"_s);
            QVERIFY(!dialog->pdfOptions().jpeg);
        }
        named<QLineEdit>(*dialog, "exportName"_L1)->setText(u"multi-result"_s);
        dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Save)->click();
        QTRY_VERIFY_WITH_TIMEOUT(status->text().endsWith("saved."_L1), WaitMs);
        QFile saved(cache.filePath(passes == 3 ? u"multi-result.png"_s : u"multi-result.pdf"_s));
        QVERIFY(saved.open(QIODevice::ReadOnly));
        if (passes == 3) {
            QCOMPARE(uchar(saved.read(25).at(24)), uchar(16));
            const QImage decoded(saved.fileName());
            QCOMPARE(decoded.depth(), 64);
            QCOMPARE(decoded.width(), page->image().frames.front().width);
            std::array<quint16, 3> samples{};
            QCOMPARE(page->read(0, {reinterpret_cast<char *>(samples.data()), 6}), 6);
            const auto pixel = decoded.pixelColor(0, 0).rgba64();
            QCOMPARE(pixel.red(), samples[0]);
            QCOMPARE(pixel.green(), samples[1]);
            QCOMPARE(pixel.blue(), samples[2]);
            button(window, "startPreview"_L1)->click();
            QTRY_VERIFY_WITH_TIMEOUT(preview->page() && scan->isEnabled(), WaitMs);
            QCOMPARE(captures(), 4);
            QVERIFY(!preview->page()->multiSampling());
            QCOMPARE(selector()->currentData().toInt(), 3);
        } else {
            const auto contents = saved.readAll();
            QVERIFY(contents.contains("/Type /Pages /Count 1 /Kids"));
            QVERIFY(contents.contains("/BitsPerComponent 16"));
        }
        window.close();
        QTRY_VERIFY_WITH_TIMEOUT(!window.isVisible(), WaitMs);
    }

    void multiScanRecovery_data()
    {
        QTest::addColumn<QByteArray>("fixture");
        QTest::addColumn<QString>("cancelStage");
        QTest::addColumn<int>("passes");
        QTest::addColumn<int>("starts");
        QTest::addColumn<int>("available");
        QTest::addColumn<int>("action");
        QTest::newRow("cancel-capture-use-three") << QByteArray("multiscan-normal") << u"Scan 4"_s << 5 << 5 << 3 << 2;
        QTest::newRow("cancel-merge-keep-previous") << QByteArray("multiscan-normal") << u"Aligning"_s << 3 << 4 << 3 << 0;
        QTest::newRow("error-use-single") << QByteArray("multiscan-fail") << QString() << 3 << 3 << 1 << 1;
        QTest::newRow("settings-drift-use-single") << QByteArray("multiscan-drift") << QString() << 3 << 3 << 1 << 1;
        QTest::newRow("unreliable-keep-previous") << QByteArray("multiscan-unreliable") << QString() << 3 << 4 << 3 << 0;
    }

    void multiScanRecovery()
    {
        QFETCH(QByteArray, fixture);
        QFETCH(QString, cancelStage);
        QFETCH(int, passes);
        QFETCH(int, starts);
        QFETCH(int, available);
        QFETCH(int, action);
        const Env preload("LD_PRELOAD", CAPTURE_FIXTURE);
        const Env scenario("NANOSCAN_CAPTURE_FIXTURE", fixture);
        QTemporaryDir cache(m_settings.filePath(u"multi-recovery-XXXXXX"_s));
        QVERIFY(cache.isValid());
        const Env localCache("XDG_CACHE_HOME", QFile::encodeName(cache.path()));
        const auto captures = [&] { return QFileInfo(cache.filePath(u"multiscan-captures"_s)).size(); };
        const auto payloads = [&] {
            QDirIterator files(cache.path(), {u"source.raw"_s, u"source.part"_s}, QDir::Files, QDirIterator::Subdirectories);
            int count = 0;
            while (files.hasNext()) {
                files.next();
                ++count;
            }
            return count;
        };
        remember(u"test:0"_s);
        MainWindow window(nullptr, options());
        window.show();
        auto *scan = button(window, "startScan"_L1);
        const auto *status = named<QLabel>(window, "scanStatus"_L1);
        QTRY_VERIFY_WITH_TIMEOUT(scan->isEnabled(), WaitMs);
        enter(named<QLineEdit>(window, "option-resolution"_L1), u"300"_s);
        QTRY_VERIFY_WITH_TIMEOUT(scan->isEnabled(), WaitMs);
        scan->click();
        auto *view = resultView(window);
        QTRY_VERIFY_WITH_TIMEOUT(view->page() && scan->isEnabled(), WaitMs);
        QCOMPARE(captures(), 1);
        auto previous = view->page();
        QVERIFY(!previous->multiSampling());
        auto *selector = named<QComboBox>(window, "scanPasses"_L1);
        activate(selector, selector->findData(passes));
        QTimer cancelWhenReady;
        connect(&cancelWhenReady, &QTimer::timeout, &window, [&] {
            auto *cancel = button(window, "cancelScan"_L1);
            if (cancel->isEnabled() && status->text().startsWith(cancelStage)
                && (!cancelStage.startsWith("Scan"_L1) || captures() == starts)) {
                cancelWhenReady.stop();
                cancel->click();
            }
        });
        if (!cancelStage.isEmpty())
            cancelWhenReady.start(2);
        scan->click();
        QTRY_VERIFY_WITH_TIMEOUT(confirmation(window), WaitMs);
        auto *recovery = confirmation(window);
        QCOMPARE(recovery->objectName(), u"multiScanRecovery"_s);
        QCOMPARE(view->page(), previous);
        QCOMPARE(captures(), starts);
        QCOMPARE(payloads(), available + 1);
        QVERIFY(recovery->text().contains(u"%1 validated scan(s) available."_s.arg(available)));
        if (fixture == "multiscan-unreliable") {
            QVERIFY(recovery->text().contains("could not be aligned reliably"_L1));
            QVERIFY(std::ranges::none_of(recovery->buttons(), [&](auto *b) {
                return recovery->buttonRole(b) == QMessageBox::ActionRole;
            }));
        }
        if (fixture == "multiscan-drift")
            QVERIFY(recovery->text().contains("settings could not be confirmed"_L1));
        const auto role = action == 2 ? QMessageBox::ActionRole
            : action == 1 ? QMessageBox::AcceptRole : QMessageBox::RejectRole;
        const auto choices = recovery->buttons();
        const auto chosen = std::ranges::find_if(choices, [&](auto *b) { return recovery->buttonRole(b) == role; });
        QVERIFY(chosen != choices.end());
        (*chosen)->click();
        if (action) {
            QTRY_VERIFY_WITH_TIMEOUT(confirmation(window), WaitMs);
            QCOMPARE(view->page(), previous);
            decide(confirmation(window), true);
            QVERIFY(view->page() != previous);
            QCOMPARE(view->page()->multiSampling().has_value(), action == 2);
            if (action == 2) {
                QCOMPARE(view->page()->multiSampling()->usedPasses, 3);
                QCOMPARE(view->page()->multiSampling()->requestedPasses, 5);
            }
        } else {
            QTRY_VERIFY_WITH_TIMEOUT(scan->isEnabled(), WaitMs);
            QCOMPARE(view->page(), previous);
        }
        QCOMPARE(captures(), starts);
        previous.reset();
        QTRY_COMPARE_WITH_TIMEOUT(payloads(), 1, WaitMs);
        window.close();
        if (confirmation(window))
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

    void pdfDocumentWorkflow()
    {
        const Env preload("LD_PRELOAD", CAPTURE_FIXTURE);
        const Env paced("NANOSCAN_CAPTURE_FIXTURE", "virtual-paced");
        remember(u"test:0"_s);
        QTemporaryDir output(m_settings.path() + u"/pdf-workflow-XXXXXX"_s);
        QVERIFY(output.isValid());
        MainWindow window(nullptr, options());
        window.show();
        auto *scan = button(window, "startScan"_L1);
        auto *save = button(window, "saveResult"_L1);
        auto *cancel = button(window, "cancelScan"_L1);
        auto *discard = button(window, "discardResult"_L1);
        auto *result = resultView(window);
        const auto *tabs = named<QTabWidget>(window, "scanViews"_L1);
        const auto *status = named<QLabel>(window, "scanStatus"_L1);
        auto *toggle = named<QAction>(*result, "togglePdfPages"_L1);
        auto *pages = named<QListWidget>(*result, "pdfPageList"_L1);
        auto *panel = named<QWidget>(*result, "pdfPagesPanel"_L1);
        QVERIFY(toggle && pages && panel && !panel->isVisible());

        const auto saveDialog = [&] {
            for (auto *dialog : window.findChildren<QDialog *>(u"saveScanDialog"_s))
                if (dialog->isVisible())
                    return dialog;
            return static_cast<QDialog *>(nullptr);
        };
        const auto accept = [&](QDialog *dialog, const QString &name) {
            named<QLineEdit>(*dialog, "exportFolder"_L1)->setText(output.path());
            named<QLineEdit>(*dialog, "exportName"_L1)->setText(name);
            dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Save)->click();
        };
        const auto verifyPdf = [&](const QString &name, int count) {
            QFile file(output.filePath(name));
            QVERIFY(file.open(QIODevice::ReadOnly));
            const auto bytes = file.readAll();
            QVERIFY(bytes.startsWith("%PDF-1.7"));
            QVERIFY(bytes.contains("/Type /Pages /Count " + QByteArray::number(count) + " /Kids"));
        };

        QTRY_VERIFY_WITH_TIMEOUT(scan->isEnabled(), WaitMs);
        scan->click();
        QTRY_VERIFY_WITH_TIMEOUT(result->page() && save->isEnabled(), WaitMs);
        const std::weak_ptr<const Capture::Page> first = result->page();
        const auto sourceDir = [this](const Capture::Target &target) {
            return m_settings.filePath(u"io.github.nanotank.NanoScanStudio-active-jobs-v1/instance-"_s
                + target.instance + u"/job-"_s + target.job);
        };
        const auto firstDir = sourceDir(result->page()->target());
        save->click();
        auto *dialog = saveDialog();
        QVERIFY(dialog);
        auto *format = named<QComboBox>(*dialog, "exportFormat"_L1);
        QCOMPARE(format->currentText(), u"PNG"_s);
        format->setCurrentText(u"PDF"_s);
        auto *compression = named<QComboBox>(*dialog, "pdfCompression"_L1);
        QCOMPARE(compression->currentText(), u"Lossless (Deflate)"_s);
        compression->setCurrentIndex(1);
        QVERIFY(named<QSpinBox>(*dialog, "jpegQuality"_L1)->isVisible());
        QVERIFY(named<QLabel>(*dialog, "exportNotice"_L1)->text().contains(u"16-bit samples to 8 bits"_s));
        compression->setCurrentIndex(0);
        accept(dialog, u"single"_s);
        QTRY_COMPARE_WITH_TIMEOUT(tabs->tabText(1), u"Scan result (saved)"_s, WaitMs);
        verifyPdf(u"single.pdf"_s, 1);
        QCOMPARE(result->page(), first.lock());
        QVERIFY(!panel->isVisible());

        toggle->trigger();
        QVERIFY(panel->isVisible());
        QCOMPARE(pages->count(), 1);
        QCOMPARE(result->page(), first.lock());
        QCOMPARE(tabs->tabText(1), u"PDF document"_s);
        toggle->trigger();
        QVERIFY(!panel->isVisible());
        scan->click();
        QTRY_COMPARE_WITH_TIMEOUT(pages->count(), 2, WaitMs);
        QVERIFY(!panel->isVisible());
        toggle->trigger();
        QVERIFY(panel->isVisible());
        QTRY_VERIFY_WITH_TIMEOUT(!pages->item(0)->icon().isNull() && !pages->item(1)->icon().isNull(), WaitMs);
        const std::weak_ptr<const Capture::Page> second = result->page();
        const auto secondDir = sourceDir(result->page()->target());
        QVERIFY(second.lock() != first.lock());
        QCOMPARE(pages->currentRow(), 1);
        named<QToolButton>(*panel, "pdfMovePageUp"_L1)->click();
        QCOMPARE(pages->currentRow(), 0);
        QCOMPARE(pages->item(0)->text(), u"Page 1"_s);
        QCOMPARE(result->page(), second.lock());
        named<QToolButton>(*panel, "pdfRotatePage"_L1)->click();
        QCOMPARE(result->page(), second.lock());
        pages->setCurrentRow(1);
        QCOMPARE(result->page(), first.lock());

        named<QToolButton>(window, "advancedSettings"_L1)->click();
        auto *readError = named<QComboBox>(window, "option-read-return-value"_L1);
        activate(readError, choiceFor(readError, u"SANE_STATUS_JAMMED"_s));
        QTRY_VERIFY_WITH_TIMEOUT(scan->isEnabled(), WaitMs);
        scan->click();
        QTRY_COMPARE_WITH_TIMEOUT(status->text(), u"The scanner could not finish the scan."_s, WaitMs);
        QCOMPARE(pages->count(), 2);
        readError = named<QComboBox>(window, "option-read-return-value"_L1);
        activate(readError, choiceFor(readError, u"Default"_s));
        QTRY_VERIFY_WITH_TIMEOUT(scan->isEnabled(), WaitMs);
        scan->click();
        QTRY_VERIFY_WITH_TIMEOUT(cancel->isEnabled(), WaitMs);
        cancel->click();
        QTRY_COMPARE_WITH_TIMEOUT(status->text(), u"Scan cancelled."_s, WaitMs);
        QCOMPARE(pages->count(), 2);
        QCOMPARE(result->page(), first.lock());
        QVERIFY(!window.close());
        QTRY_VERIFY(confirmation(window));
        QVERIFY(confirmation(window)->text().contains(u"unsaved PDF document"_s));
        decide(confirmation(window), false);
        QVERIFY(window.isVisible() && pages->count() == 2);

        save->click();
        dialog = saveDialog();
        QVERIFY(dialog);
        format = named<QComboBox>(*dialog, "exportFormat"_L1);
        QCOMPARE(format->currentText(), u"PDF"_s);
        QVERIFY(!format->isEnabled() && format->count() == 1);
        accept(dialog, u"multiple"_s);
        QTRY_COMPARE_WITH_TIMEOUT(tabs->tabText(1), u"PDF document (saved)"_s, WaitMs);
        verifyPdf(u"multiple.pdf"_s, 2);
        QCOMPARE(result->page(), first.lock());
        QCOMPARE(pages->count(), 2);
        named<QToolButton>(*panel, "pdfRemovePage"_L1)->click();
        QCOMPARE(pages->count(), 1);
        QCOMPARE(result->page(), second.lock());
        QCOMPARE(tabs->tabText(1), u"PDF document"_s);
        discard->click();
        QTRY_VERIFY(confirmation(window));
        decide(confirmation(window), true);
        QCOMPARE(tabs->tabText(1), u"Scan result"_s);
        QVERIFY(!result->page() && !panel->isVisible());
        QTRY_VERIFY_WITH_TIMEOUT(first.expired() && second.expired(), WaitMs);
        QTRY_VERIFY_WITH_TIMEOUT(!QFileInfo::exists(firstDir) && !QFileInfo::exists(secondDir), WaitMs);
        verifyPdf(u"multiple.pdf"_s, 2);
        window.close();
        QTRY_VERIFY_WITH_TIMEOUT(!window.isVisible(), WaitMs);
    }

    void preferredScanSource()
    {
        const Env preload("LD_PRELOAD", CAPTURE_FIXTURE);
        const auto flatbed = u"Flatbed"_s;
        const auto adf = u"Automatic Document Feeder"_s;
        QSettings().setValue(u"Scanners/registry"_s, QVariantMap{
            {u"devices"_s, QVariantList{
                QVariantMap{{u"id"_s, u"test:0"_s}, {u"name"_s, u"First scanner"_s}},
                QVariantMap{{u"id"_s, u"test:1"_s}, {u"name"_s, u"Second scanner"_s}}}},
            {u"selected"_s, u"test:0"_s},
        });
        const auto stored = [](int index) {
            return QSettings().value(u"Scanners/registry"_s).toMap().value(u"devices"_s)
                .toList().at(index).toMap().value(u"source"_s).toString();
        };
        const auto current = [](const MainWindow &window) {
            const auto *source = named<QComboBox>(window, "option-source"_L1);
            return source && source->isEnabled() ? source->currentData().value<QJsonValue>().toString() : QString();
        };

        {
            const Env scenario("NANOSCAN_CAPTURE_FIXTURE", "source-adf-default");
            MainWindow window(nullptr, options());
            window.show();
            QTRY_COMPARE_WITH_TIMEOUT(current(window), flatbed, WaitMs);
            QVERIFY(stored(0).isEmpty());
            auto *source = named<QComboBox>(window, "option-source"_L1);
            activate(source, choiceFor(source, adf));
            QTRY_COMPARE_WITH_TIMEOUT(current(window), adf, WaitMs);
            QCOMPARE(stored(0), adf);
            auto *picker = named<QComboBox>(window, "scannerPicker"_L1);
            activate(picker, picker->findData(u"test:1"_s));
            QTRY_COMPARE_WITH_TIMEOUT(current(window), flatbed, WaitMs);
            QVERIFY(stored(1).isEmpty());
            activate(picker, picker->findData(u"test:0"_s));
            QTRY_COMPARE_WITH_TIMEOUT(current(window), adf, WaitMs);
            window.close();
            QTRY_VERIFY_WITH_TIMEOUT(!window.isVisible(), WaitMs);
        }

        for (const auto *scenario : {"source-bed-default", "source-bed-only", "source-reject"}) {
            const Env fixture("NANOSCAN_CAPTURE_FIXTURE", scenario);
            MainWindow restarted(nullptr, options());
            restarted.show();
            const auto expected = QByteArrayView(scenario) == "source-bed-default" ? adf : flatbed;
            QTRY_COMPARE_WITH_TIMEOUT(current(restarted), expected, WaitMs);
            QCOMPARE(stored(0), adf);
            restarted.close();
            QTRY_VERIFY_WITH_TIMEOUT(!restarted.isVisible(), WaitMs);
        }
        {
            const Env scenario("NANOSCAN_CAPTURE_FIXTURE", "source-adjusted");
            MainWindow window(nullptr, options());
            window.show();
            QTRY_COMPARE_WITH_TIMEOUT(current(window), flatbed, WaitMs);
            QCOMPARE(stored(0), adf);
            auto *source = named<QComboBox>(window, "option-source"_L1);
            activate(source, choiceFor(source, adf));
            QTRY_COMPARE_WITH_TIMEOUT(current(window), flatbed, WaitMs);
            QCOMPARE(stored(0), flatbed);
            window.close();
            QTRY_VERIFY_WITH_TIMEOUT(!window.isVisible(), WaitMs);
        }
    }

    void scanProfiles()
    {
        remember(u"test:0"_s);
        QTemporaryDir output(m_settings.path() + u"/profile-output-XXXXXX"_s);
        QVERIFY(output.isValid());
        const auto depth = [](const MainWindow &window) {
            const auto *selector = named<QComboBox>(window, "option-depth"_L1);
            return selector ? selector->currentData().value<QJsonValue>().toInt() : -1;
        };
        const auto preview = [](const MainWindow &window) {
            return qobject_cast<ScanView *>(named<QTabWidget>(window, "scanViews"_L1)->widget(0));
        };
        const auto profileName = [](MainWindow &window, QLatin1StringView action, const QString &name) {
            auto *command = named<QAction>(window, action);
            QVERIFY(command);
            QTimer::singleShot(0, &window, [&window, name] {
                if (auto *dialog = window.findChild<QInputDialog *>()) {
                    dialog->setTextValue(name);
                    dialog->accept();
                }
            });
            command->trigger();
        };
        const auto resolution = [](const MainWindow &window) {
            return named<QLineEdit>(window, "option-resolution"_L1)->text().toDouble();
        };
        QRectF area;
        {
            MainWindow window(nullptr, options());
            window.show();
            const auto *scan = button(window, "startScan"_L1);
            QTRY_VERIFY_WITH_TIMEOUT(scan->isEnabled(), WaitMs);
            QCOMPARE(depth(window), 16);
            enter(named<QLineEdit>(window, "option-resolution"_L1), u"75"_s);
            QTRY_VERIFY_WITH_TIMEOUT(scan->isEnabled() && resolution(window) == 75.0, WaitMs);
            auto *settings = openSettings(window);
            QVERIFY(settings);
            auto *previewResolution = named<QDoubleSpinBox>(*settings, "preview-resolution"_L1);
            QVERIFY(previewResolution);
            previewResolution->setValue(90);
            emit previewResolution->editingFinished();
            settings->reject();
            named<QDoubleSpinBox>(window, "safetyMargin"_L1)->setValue(2.5);
            named<QDoubleSpinBox>(*preview(window), "areaWidth"_L1)->setValue(12);
            named<QDoubleSpinBox>(*preview(window), "areaHeight"_L1)->setValue(13);
            area = preview(window)->selection();
            QVERIFY(area.isValid());
            ImageExport::Options exportOptions;
            exportOptions.format = ImageExport::Format::Tiff;
            exportOptions.tiffCompressed = false;
            setSavePreferences({output.path(), exportOptions});

            auto *picker = named<QComboBox>(window, "scanProfilePicker"_L1);
            QVERIFY(picker && !picker->isEnabled());
            profileName(window, "createScanProfile"_L1, u"Reference"_s);
            QCOMPARE(picker->currentText(), u"Reference"_s);
            profileName(window, "duplicateScanProfile"_L1, u"Duplicate"_s);
            QCOMPARE(picker->currentText(), u"Duplicate"_s);
            profileName(window, "renameScanProfile"_L1, u"Adjusted"_s);
            QCOMPARE(picker->count(), 3);
            named<QDoubleSpinBox>(window, "safetyMargin"_L1)->setValue(3.25);
            named<QAction>(window, "updateScanProfile"_L1)->trigger();
            QCOMPARE(picker->currentText(), u"Adjusted"_s);

            enter(named<QLineEdit>(window, "option-resolution"_L1), u"50"_s);
            QTRY_VERIFY_WITH_TIMEOUT(scan->isEnabled() && resolution(window) == 50.0, WaitMs);
            auto *depthChoice = named<QComboBox>(window, "option-depth"_L1);
            int eightBit = -1;
            for (int i = 0; i < depthChoice->count(); ++i)
                if (depthChoice->itemData(i).value<QJsonValue>().toInt() == 8)
                    eightBit = i;
            QVERIFY(eightBit >= 0);
            activate(depthChoice, eightBit);
            QTRY_VERIFY_WITH_TIMEOUT(scan->isEnabled() && depth(window) == 8, WaitMs);
            preview(window)->restoreProfileArea({});
            setSavePreferences({output.path(), {}});
            activate(picker, picker->findText(u"Reference"_s));
            QTRY_VERIFY_WITH_TIMEOUT(scan->isEnabled() && depth(window) == 16 && resolution(window) == 75.0, WaitMs);
            QCOMPARE(preview(window)->selection(), area);
            QCOMPARE(previewDpi(window), std::optional(90.0));
            QCOMPARE(named<QDoubleSpinBox>(window, "safetyMargin"_L1)->value(), 2.5);
            QCOMPARE(savePreferences().options.format, ImageExport::Format::Tiff);
            QVERIFY(!savePreferences().options.tiffCompressed);
            QVERIFY(savePreferences().folder == output.path());
            activate(picker, picker->findText(u"Adjusted"_s));
            QTRY_COMPARE_WITH_TIMEOUT(named<QDoubleSpinBox>(window, "safetyMargin"_L1)->value(), 3.25, WaitMs);
            named<QAction>(window, "deleteScanProfile"_L1)->trigger();
            QTRY_VERIFY(confirmation(window));
            decide(confirmation(window), true);
            QCOMPARE(picker->count(), 2);
            QSettings().sync();
            window.close();
            QTRY_VERIFY_WITH_TIMEOUT(!window.isVisible(), WaitMs);
        }

        const Env preload("LD_PRELOAD", CAPTURE_FIXTURE);
        const Env limited("NANOSCAN_CAPTURE_FIXTURE", "profile-depth-eight");
        MainWindow restarted(nullptr, options());
        restarted.show();
        auto *picker = named<QComboBox>(restarted, "scanProfilePicker"_L1);
        QTRY_VERIFY_WITH_TIMEOUT(picker->isEnabled() && button(restarted, "startScan"_L1)->isEnabled(), WaitMs);
        QCOMPARE(picker->count(), 2);
        QCOMPARE(picker->itemText(1), u"Reference"_s);
        QCOMPARE(picker->currentIndex(), 0);
        QCOMPARE(depth(restarted), 8);
        activate(picker, 1);
        QTRY_VERIFY_WITH_TIMEOUT(named<QMessageBox>(restarted, "scanProfileDifferences"_L1), WaitMs);
        auto *warning = named<QMessageBox>(restarted, "scanProfileDifferences"_L1);
        QVERIFY(warning->text().contains(u"Depth"_s, Qt::CaseInsensitive));
        QCOMPARE(depth(restarted), 8);
        QCOMPARE(resolution(restarted), 75.0);
        QCOMPARE(preview(restarted)->selection(), area);
        QVERIFY(!button(restarted, "startScan"_L1)->isEnabled());
        warning->accept();
        QTRY_VERIFY_WITH_TIMEOUT(button(restarted, "startScan"_L1)->isEnabled(), WaitMs);
        restarted.close();
        QTRY_VERIFY_WITH_TIMEOUT(!restarted.isVisible(), WaitMs);
    }

    void defaultScanProfile()
    {
        QTemporaryDir output(m_settings.path() + u"/default-profile-output-XXXXXX"_s);
        QVERIFY(output.isValid());
        const auto option = [](const QString &name, const QString &type, const QString &unit, const QJsonValue &value) {
            return QJsonObject{{u"name"_s, name}, {u"type"_s, type}, {u"unit"_s, unit}, {u"value"_s, value}};
        };
        ScanProfile standard;
        standard.id = u"default-reference"_s;
        standard.name = u"Reference"_s;
        standard.scannerOptions = {option(u"source"_s, u"string"_s, u"none"_s, u"Flatbed"_s),
                                   option(u"mode"_s, u"string"_s, u"none"_s, u"Gray"_s),
                                   option(u"depth"_s, u"int"_s, u"none"_s, 16),
                                   option(u"resolution"_s, u"int"_s, u"dpi"_s, 75)};
        standard.previewResolutions.insert(u"resolution"_s, 90);
        standard.selection = QRectF(2, 3, 12, 13);
        standard.marginEnabled = false;
        standard.margin = 2.5;
        standard.output.folder = output.path();
        standard.output.options.format = ImageExport::Format::Tiff;
        standard.output.options.tiffCompressed = false;
        standard.scanPasses = 3;
        ScanProfile manual;
        manual.id = u"other-reference"_s;
        manual.name = u"Manual"_s;
        manual.scannerOptions = {option(u"resolution"_s, u"int"_s, u"dpi"_s, 100)};
        manual.output.folder = output.path();
        ScanProfiles::save({standard, manual});
        auto storedProfiles = QSettings().value(u"ScanProfiles/profiles-v1"_s).toList();
        auto olderProfile = storedProfiles.at(1).toMap();
        olderProfile.remove(u"scanPasses"_s);
        storedProfiles[1] = olderProfile;
        QSettings().setValue(u"ScanProfiles/profiles-v1"_s, storedProfiles);
        const auto adf = u"Automatic Document Feeder"_s;
        QSettings().setValue(u"Scanners/registry"_s, QVariantMap{
            {u"devices"_s, QVariantList{
                QVariantMap{{u"id"_s, u"test:0"_s}, {u"name"_s, u"First scanner"_s}, {u"source"_s, adf}},
                QVariantMap{{u"id"_s, u"test:1"_s}, {u"name"_s, u"Second scanner"_s}, {u"defaultProfile"_s, manual.id}}}},
            {u"selected"_s, u"test:0"_s},
        });
        const auto stored = [](int index) {
            return QSettings().value(u"Scanners/registry"_s).toMap().value(u"devices"_s)
                .toList().at(index).toMap().value(u"defaultProfile"_s).toString();
        };
        const auto resolution = [](const MainWindow &window) {
            const auto *field = named<QLineEdit>(window, "option-resolution"_L1);
            return field ? field->text().toDouble() : -1;
        };
        const auto preview = [](const MainWindow &window) {
            return qobject_cast<ScanView *>(named<QTabWidget>(window, "scanViews"_L1)->widget(0));
        };
        const auto doAction = [](MainWindow &window, QLatin1StringView name) {
            auto *action = named<QAction>(window, name);
            QVERIFY(action);
            QMetaObject::invokeMethod(action->parent(), "aboutToShow");
            QVERIFY(action->isEnabled());
            action->trigger();
        };
        {
            MainWindow window(nullptr, options());
            window.show();
            const auto *scan = button(window, "startScan"_L1);
            auto *profiles = named<QComboBox>(window, "scanProfilePicker"_L1);
            auto *scanners = named<QComboBox>(window, "scannerPicker"_L1);
            QTRY_VERIFY_WITH_TIMEOUT(scan->isEnabled(), WaitMs);
            QCOMPARE(profiles->currentIndex(), 0);
            QVERIFY(profiles->itemIcon(1).isNull() && profiles->itemIcon(2).isNull());

            activate(profiles, 1);
            QTRY_VERIFY_WITH_TIMEOUT((scan->isEnabled() && resolution(window) == 75.0) || confirmation(window), WaitMs);
            auto *unexpected = confirmation(window);
            QVERIFY2(!unexpected, unexpected ? qPrintable(unexpected->text()) : "");
            QCOMPARE(named<QComboBox>(window, "scanPasses"_L1)->currentData().toInt(), 3);
            doAction(window, "setDefaultScanProfile"_L1);
            QCOMPARE(stored(0), standard.id);
            QVERIFY(!profiles->itemIcon(1).pixmap(16).isNull());
            QCOMPARE(profiles->itemData(1, Qt::AccessibleDescriptionRole).toString(), u"Default profile for this scanner"_s);

            activate(profiles, 2);
            QTRY_VERIFY_WITH_TIMEOUT(scan->isEnabled() && resolution(window) == 100.0, WaitMs);
            QCOMPARE(named<QComboBox>(window, "scanPasses"_L1)->currentData().toInt(), 1);
            QCOMPARE(stored(0), standard.id);
            QVERIFY(!profiles->itemIcon(1).isNull() && profiles->itemIcon(2).isNull());
            doAction(window, "setDefaultScanProfile"_L1);
            QCOMPARE(stored(0), manual.id);
            QVERIFY(profiles->itemIcon(1).isNull() && !profiles->itemIcon(2).isNull());
            activate(profiles, 1);
            QTRY_VERIFY_WITH_TIMEOUT(scan->isEnabled() && resolution(window) == 75.0, WaitMs);
            doAction(window, "setDefaultScanProfile"_L1);
            QCOMPARE(stored(0), standard.id);
            QCOMPARE(stored(1), manual.id);

            activate(scanners, scanners->findData(u"test:1"_s));
            QTRY_VERIFY_WITH_TIMEOUT(scanners->isEnabled(), WaitMs);
            QCOMPARE(profiles->currentData().toString(), standard.id);
            QVERIFY(profiles->itemIcon(1).isNull() && !profiles->itemIcon(2).isNull());
            activate(scanners, scanners->findData(u"test:0"_s));
            QTRY_VERIFY_WITH_TIMEOUT(scanners->isEnabled(), WaitMs);
            QVERIFY(!profiles->itemIcon(1).isNull() && profiles->itemIcon(2).isNull());
            window.close();
            QTRY_VERIFY_WITH_TIMEOUT(!window.isVisible(), WaitMs);
            QSettings().sync();
        }

        {
            MainWindow restarted(nullptr, options());
            restarted.show();
            QTRY_VERIFY_WITH_TIMEOUT(button(restarted, "startScan"_L1)->isEnabled() && resolution(restarted) == 75.0, WaitMs);
            const auto *profiles = named<QComboBox>(restarted, "scanProfilePicker"_L1);
            QCOMPARE(profiles->currentData().toString(), standard.id);
            QCOMPARE(named<QComboBox>(restarted, "option-source"_L1)->currentData().value<QJsonValue>().toString(), u"Flatbed"_s);
            QCOMPARE(named<QComboBox>(restarted, "option-mode"_L1)->currentData().value<QJsonValue>().toString(), u"Gray"_s);
            QCOMPARE(named<QComboBox>(restarted, "scanPasses"_L1)->currentData().toInt(), 3);
            QCOMPARE(previewDpi(restarted), std::optional(90.0));
            QCOMPARE(preview(restarted)->selection(), standard.selection);
            QCOMPARE(named<QDoubleSpinBox>(restarted, "safetyMargin"_L1)->value(), 2.5);
            QVERIFY(!named<QCheckBox>(restarted, "marginEnabled"_L1)->isChecked());
            QCOMPARE(savePreferences().options.format, ImageExport::Format::Tiff);
            QVERIFY(!savePreferences().options.tiffCompressed);
            QVERIFY(savePreferences().folder == output.path());
            QVERIFY(!resultView(restarted)->page() && !preview(restarted)->page());
            restarted.close();
            QTRY_VERIFY_WITH_TIMEOUT(!restarted.isVisible(), WaitMs);
        }

        {
            const Env preload("LD_PRELOAD", CAPTURE_FIXTURE);
            const Env limited("NANOSCAN_CAPTURE_FIXTURE", "profile-depth-eight");
            MainWindow restarted(nullptr, options());
            restarted.show();
            QTRY_VERIFY_WITH_TIMEOUT(named<QMessageBox>(restarted, "scanProfileDifferences"_L1), WaitMs);
            auto *warning = named<QMessageBox>(restarted, "scanProfileDifferences"_L1);
            QVERIFY(warning->text().contains(u"depth"_s, Qt::CaseInsensitive));
            QCOMPARE(named<QComboBox>(restarted, "option-depth"_L1)->currentData().value<QJsonValue>().toInt(), 8);
            QTRY_COMPARE_WITH_TIMEOUT(resolution(restarted), 75.0, WaitMs);
            QCOMPARE(stored(0), standard.id);
            QVERIFY(!resultView(restarted)->page());
            warning->accept();
            auto *profiles = named<QComboBox>(restarted, "scanProfilePicker"_L1);
            activate(profiles, 2);
            QTRY_VERIFY_WITH_TIMEOUT(button(restarted, "startScan"_L1)->isEnabled() && resolution(restarted) == 100.0, WaitMs);
            doAction(restarted, "clearDefaultScanProfile"_L1);
            QVERIFY(stored(0).isEmpty() && profiles->itemIcon(1).isNull());
            QCOMPARE(stored(1), manual.id);

            doAction(restarted, "deleteScanProfile"_L1);
            QTRY_VERIFY(confirmation(restarted));
            decide(confirmation(restarted), true);
            QVERIFY(stored(1).isEmpty());
            QCOMPARE(profiles->count(), 2);
            restarted.close();
            QTRY_VERIFY_WITH_TIMEOUT(!restarted.isVisible(), WaitMs);
        }

        MainWindow withoutDefault(nullptr, options());
        withoutDefault.show();
        QTRY_VERIFY_WITH_TIMEOUT(button(withoutDefault, "startScan"_L1)->isEnabled(), WaitMs);
        QCOMPARE(named<QComboBox>(withoutDefault, "scanProfilePicker"_L1)->currentIndex(), 0);
        QCOMPARE(named<QComboBox>(withoutDefault, "option-source"_L1)->currentData().value<QJsonValue>().toString(), adf);
        QTRY_COMPARE_WITH_TIMEOUT(resolution(withoutDefault), 50.0, WaitMs);
        QVERIFY(!resultView(withoutDefault)->page() && !preview(withoutDefault)->page());
        withoutDefault.close();
        QTRY_VERIFY_WITH_TIMEOUT(!withoutDefault.isVisible(), WaitMs);
    }

    void externalHandoff()
    {
        if (!qEnvironmentVariableIsSet("DBUS_SESSION_BUS_ADDRESS"))
            QSKIP("Run the external handoff test under dbus-run-session.");
        const Env preload("LD_PRELOAD", CAPTURE_FIXTURE);
        const Env capture("NANOSCAN_CAPTURE_FIXTURE", "samples");
        QTemporaryDir exchange(m_settings.path() + u"/handoff with spaces-XXXXXX"_s);
        QVERIFY(exchange.isValid());
        // GIO may have cached its application directories in earlier settings tests.
        // The explicit export directory is read on each application lookup.
        const Env exportRoot("FLATPAK_USER_DIR", QFile::encodeName(exchange.path()));
        const Env dataRoot("XDG_DATA_HOME", QFile::encodeName(exchange.path()));
        const Env cacheRoot("XDG_CACHE_HOME", QFile::encodeName(exchange.path()));
        const Env receiptRoot("NANOSCAN_TEST_HANDOFF_DIR", QFile::encodeName(exchange.path()));
        QVERIFY(QDir(exchange.path()).mkpath(u"exports/share/applications"_s));
        const auto appId = u"org.nanotank.ScanHandoffFixture.desktop"_s;
        QFile desktop(exchange.filePath(u"exports/share/applications/"_s + appId));
        QVERIFY(desktop.open(QIODevice::WriteOnly));
        const auto iconPath = exchange.filePath(u"fixture.png"_s);
        QImage icon(16, 16, QImage::Format_RGB32);
        icon.fill(Qt::magenta);
        QVERIFY(icon.save(iconPath));
        const QByteArray entry = "[Desktop Entry]\nType=Application\nName=Handoff fixture\nDBusActivatable=true\nExec=\""
            + QByteArray(HANDOFF_PEER) + "\" %f\nIcon=" + QFile::encodeName(iconPath) + "\n";
        QCOMPARE(desktop.write(entry), entry.size());
        desktop.close();
        QProcess peer;
        peer.setStandardErrorFile(QProcess::nullDevice());
        peer.start(QStringLiteral(HANDOFF_PEER));
        const auto stopPeer = qScopeGuard([&] {
            if (peer.state() != QProcess::NotRunning) {
                peer.terminate();
                if (!peer.waitForFinished(2000)) {
                    peer.kill();
                    peer.waitForFinished();
                }
            }
        });
        QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(exchange.filePath(u"ready"_s)), WaitMs);

        remember(u"test:0"_s);
        MainWindow window(nullptr, options());
        window.show();
        auto *open = button(window, "openExternal"_L1);
        auto *settings = button(window, "applicationSettings"_L1);
        auto *scan = button(window, "startScan"_L1);
        auto *result = resultView(window);
        const auto *tabs = named<QTabWidget>(window, "scanViews"_L1);
        const auto *status = named<QLabel>(window, "scanStatus"_L1);
        QVERIFY(!open->isEnabled() && !open->icon().isNull());
        QCOMPARE(open->toolTip(), u"Set a target application in Settings."_s);
        const auto fallback = open->icon().pixmap(16).toImage();
        settings->click();
        auto *dialog = named<QDialog>(window, "applicationSettingsDialog"_L1);
        QVERIFY(dialog && dialog->isVisible());
        auto *picker = named<QComboBox>(*dialog, "externalTargetPicker"_L1);
        const int installed = picker->findText(u"Handoff fixture"_s);
        QVERIFY(installed > 0);
        activate(picker, installed);
        QCOMPARE(ExternalApps::configuredTarget().value, appId);
        QVERIFY(!open->isEnabled() && open->icon().pixmap(16).toImage() != fallback);
        QCOMPARE(open->toolTip(), u"There is no scan result yet."_s);
        dialog->close();
        QTRY_VERIFY_WITH_TIMEOUT(scan->isEnabled(), WaitMs);
        scan->click();
        QTRY_VERIFY_WITH_TIMEOUT(result->page() && open->isEnabled(), WaitMs);
        const auto page = result->page();
        const auto received = exchange.filePath(u"received"_s);
        const auto receivedPath = [&] {
            QFile receipt(received);
            return receipt.open(QIODevice::ReadOnly) ? QFile::decodeName(receipt.readAll()) : QString();
        };

        open->click();
        QVERIFY(!open->isEnabled());
        QTRY_COMPARE_WITH_TIMEOUT(status->text(), u"Scan sent to Handoff fixture."_s, WaitMs);
        QTRY_VERIFY_WITH_TIMEOUT(!receivedPath().isEmpty(), WaitMs);
        const auto first = receivedPath();
        QVERIFY(peer.state() == QProcess::Running);
        QVERIFY(QFileInfo(first).permissions().testFlag(QFileDevice::ReadOwner));
        QVERIFY(!(QFileInfo(first).permissions() & (QFileDevice::ReadGroup | QFileDevice::ReadOther)));
        const std::unique_ptr<TIFF, decltype(&TIFFClose)> tiff(TIFFOpen(QFile::encodeName(first).constData(), "r"), TIFFClose);
        QVERIFY(tiff);
        uint32_t width = 0, height = 0;
        uint16_t depth = 0, channels = 0, compression = 0;
        float x = 0, y = 0;
        QVERIFY(TIFFGetField(tiff.get(), TIFFTAG_IMAGEWIDTH, &width));
        QVERIFY(TIFFGetField(tiff.get(), TIFFTAG_IMAGELENGTH, &height));
        QVERIFY(TIFFGetField(tiff.get(), TIFFTAG_BITSPERSAMPLE, &depth));
        QVERIFY(TIFFGetField(tiff.get(), TIFFTAG_SAMPLESPERPIXEL, &channels));
        QVERIFY(TIFFGetField(tiff.get(), TIFFTAG_COMPRESSION, &compression));
        QVERIFY(TIFFGetField(tiff.get(), TIFFTAG_XRESOLUTION, &x));
        QVERIFY(TIFFGetField(tiff.get(), TIFFTAG_YRESOLUTION, &y));
        const auto &frame = page->image().frames.front();
        QCOMPARE(width, uint32_t(frame.width));
        QCOMPARE(height, uint32_t(frame.height()));
        QCOMPARE(depth, frame.depth);
        QCOMPARE(channels, 3);
        QCOMPARE(compression, COMPRESSION_ADOBE_DEFLATE);
        QCOMPARE(x, float(*page->image().geometry.xDpi));
        QCOMPARE(y, float(*page->image().geometry.yDpi));
        QByteArray exported(TIFFScanlineSize(tiff.get()), Qt::Uninitialized);
        QByteArray original(exported.size(), Qt::Uninitialized);
        for (unsigned row = 0; row < height; ++row) {
            QCOMPARE(TIFFReadScanline(tiff.get(), exported.data(), row, 0), 1);
            QCOMPARE(page->read(row * frame.stride, std::span(original.data(), size_t(original.size()))), original.size());
            QCOMPARE(exported, original);
        }
        QCOMPARE(result->page(), page);
        QCOMPARE(tabs->tabText(1), u"Scan result"_s);

        auto profile = QColorSpace(QColorSpace::SRgb).iccProfile();
        QVERIFY(profile.size() >= 132);
        QVERIFY(!page->withScannerProfile(profile));
        profile.replace(12, 4, "scnr"); // Reusable RGB matrix and TRCs in a synthetic input profile.
        QFile profileFile(exchange.filePath(u"reference.icc"_s));
        QVERIFY(profileFile.open(QIODevice::WriteOnly));
        QCOMPARE(profileFile.write(profile), profile.size());
        profileFile.close();
        auto *profileAction = named<QAction>(window, "scannerIccProfile"_L1);
        QVERIFY(profileAction && profileAction->isEnabled());
        QTimer::singleShot(0, &window, [&] {
            if (auto *box = confirmation(window)) {
                QTimer::singleShot(0, &window, [&] {
                    if (auto *files = window.findChild<QFileDialog *>()) {
                        files->selectFile(profileFile.fileName());
                        QMetaObject::invokeMethod(files, "accept");
                    }
                });
                for (auto *choice : box->buttons())
                    if (box->buttonRole(choice) == QMessageBox::AcceptRole)
                        choice->click();
            }
        });
        profileAction->trigger();
        const auto assigned = result->page();
        QVERIFY(assigned != page);
        QCOMPARE(assigned->iccProfile(), profile);
        QCOMPARE(assigned->target(), page->target());
        QVERIFY(assigned->withScannerProfile({})->iccProfile().isEmpty());
        QVERIFY(page->iccProfile().isEmpty());
        const auto compareProfile = [&](const QString &path) {
            const std::unique_ptr<TIFF, decltype(&TIFFClose)> reader(
                TIFFOpen(QFile::encodeName(path).constData(), "r"), TIFFClose);
            QVERIFY(reader);
            char *bytes = nullptr;
            uint32_t size = 0;
            QVERIFY(TIFFGetField(reader.get(), TIFFTAG_ICCPROFILE, &size, &bytes));
            QCOMPARE(QByteArrayView(bytes, size), QByteArrayView(profile));
        };

        button(window, "saveResult"_L1)->click();
        auto *saveDialog = named<QDialog>(window, "saveScanDialog"_L1);
        QVERIFY(saveDialog && saveDialog->isVisible());
        named<QLineEdit>(*saveDialog, "exportFolder"_L1)->setText(exchange.path());
        named<QLineEdit>(*saveDialog, "exportName"_L1)->setText(u"saved-icc"_s);
        named<QComboBox>(*saveDialog, "exportFormat"_L1)->setCurrentText(u"TIFF"_s);
        saveDialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Save)->click();
        QTRY_COMPARE_WITH_TIMEOUT(tabs->tabText(1), u"Scan result (saved)"_s, WaitMs);
        compareProfile(exchange.filePath(u"saved-icc.tiff"_s));

        settings->click();
        dialog = named<QDialog>(window, "applicationSettingsDialog"_L1);
        QVERIFY(dialog && dialog->isVisible());
        auto *choose = button(*dialog, "chooseExternalProgram"_L1);
        QTimer::singleShot(0, dialog, [dialog] {
            auto *picker = dialog->findChild<QFileDialog *>();
            if (picker) {
                picker->selectFile(QStringLiteral(HANDOFF_PEER));
                QMetaObject::invokeMethod(picker, "accept");
            }
        });
        choose->click();
        QVERIFY(ExternalApps::configuredTarget().kind == ExternalApps::Kind::Program);
        QVERIFY(ExternalApps::configuredTarget().value == QStringLiteral(HANDOFF_PEER));
        QVERIFY(open->icon().pixmap(16).toImage() == fallback);
        dialog->close();
        QVERIFY(QFile::remove(received));
        open->click();
        QTRY_VERIFY_WITH_TIMEOUT(!receivedPath().isEmpty(), WaitMs);
        QTRY_VERIFY_WITH_TIMEOUT(open->isEnabled(), WaitMs);
        QVERIFY(first != receivedPath() && QFile::exists(first));
        compareProfile(receivedPath());
        QCOMPARE(result->page(), assigned);
        QCOMPARE(tabs->tabText(1), u"Scan result (saved)"_s);

        settings->click();
        dialog = named<QDialog>(window, "applicationSettingsDialog"_L1);
        QVERIFY(dialog && dialog->isVisible());
        button(*dialog, "removeExternalTarget"_L1)->click();
        QVERIFY(ExternalApps::configuredTarget().kind == ExternalApps::Kind::None);
        QVERIFY(!open->isEnabled());
        QCOMPARE(open->toolTip(), u"Set a target application in Settings."_s);
        dialog->close();
        ExternalApps::setConfiguredTarget({ExternalApps::Kind::Program, exchange.filePath(u"missing"_s)});
        QEvent activation(QEvent::ActivationChange);
        QApplication::sendEvent(&window, &activation);
        QVERIFY(!open->isEnabled());
        QVERIFY(open->toolTip().contains(u"unavailable"_s));

        // Still an executable file, but the interpreter cannot be started.
        QFile broken(exchange.filePath(u"broken-program"_s));
        QVERIFY(broken.open(QIODevice::WriteOnly));
        QVERIFY(broken.write("#!/nonexistent-nanoscan-test-interpreter\n") > 0);
        broken.close();
        QVERIFY(broken.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
        ExternalApps::setConfiguredTarget({ExternalApps::Kind::Program, broken.fileName()});
        QApplication::sendEvent(&window, &activation);
        QVERIFY(open->isEnabled());
        const QDir handoffRoot(QFileInfo(first).dir().absoluteFilePath(u".."_s));
        const auto count = handoffRoot.entryList({u"handoff-*"_s}, QDir::Dirs).size();
        open->click();
        QTRY_COMPARE_WITH_TIMEOUT(status->text(), u"The target application could not be opened."_s, WaitMs);
        QCOMPARE(handoffRoot.entryList({u"handoff-*"_s}, QDir::Dirs).size(), count);
        QCOMPARE(result->page(), assigned);
        QCOMPARE(tabs->tabText(1), u"Scan result (saved)"_s);

        window.close();
        QTRY_VERIFY_WITH_TIMEOUT(!window.isVisible(), WaitMs);
    }

    void externalHandoffCleanup()
    {
        const auto fresh = ExternalApps::createHandoff();
        const auto stale = ExternalApps::createHandoff();
        const auto foreign = ExternalApps::createHandoff();
        QVERIFY(fresh && stale && foreign);
        for (const auto &directory : {fresh, stale, foreign}) {
            QFile sample(ExternalApps::handoffPath(*directory));
            QVERIFY(sample.open(QIODevice::WriteOnly));
            QCOMPARE(sample.write("fixture"), 7);
            QVERIFY(sample.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner));
            // QFile remains open only until the fixture has been written.
        }
        QVERIFY(QDir(foreign->path()).mkdir(u"unknown"_s));
        const auto older = QDateTime::currentSecsSinceEpoch() - 8 * 24 * 60 * 60;
        const timespec times[]{{older, 0}, {older, 0}};
        for (const auto &directory : {stale, foreign})
            QCOMPARE(::utimensat(AT_FDCWD, QFile::encodeName(directory->path()).constData(), times, 0), 0);
        ExternalApps::cleanOldHandoffs();
        QVERIFY(QFileInfo::exists(ExternalApps::handoffPath(*fresh)));
        QVERIFY(!QFileInfo::exists(stale->path()));
        QVERIFY(QFileInfo::exists(ExternalApps::handoffPath(*foreign)));
    }

    void flatpakGimpHandoff()
    {
        if (!qEnvironmentVariableIsSet("NANOSCAN_TEST_FLATPAK_GIMP"))
            QSKIP("Set NANOSCAN_TEST_FLATPAK_GIMP to run GIMP with a local document portal.");
        const Env preload("LD_PRELOAD", CAPTURE_FIXTURE);
        const Env capture("NANOSCAN_CAPTURE_FIXTURE", "multiscan-normal");
        QTemporaryDir data(m_settings.path() + u"/gimp-desktop-XXXXXX"_s);
        QTemporaryDir receipt(m_settings.path() + u"/gimp-receipt-XXXXXX"_s);
        QVERIFY(data.isValid() && receipt.isValid());
        const Env dataRoot("XDG_DATA_HOME", QFile::encodeName(data.path()));
        const auto installed = ExternalApps::application({ExternalApps::Kind::Desktop, u"org.gimp.GIMP.desktop"_s});
        QVERIFY(installed && !installed->icon.pixmap(24).isNull());
        QVERIFY(QDir(data.path()).mkdir(u"applications"_s));
        QFile batch(receipt.filePath(u"batch.py"_s));
        QVERIFY(batch.open(QIODevice::WriteOnly));
        QVERIFY(batch.write(
            "from gi.repository import Gimp\n"
            "from pathlib import Path\n"
            "import os\n"
            "image, = Gimp.get_images()\n"
            "root = Path(os.environ['NANOSCAN_GIMP_RECEIPT'])\n"
            "(root / 'loaded').write_text(f'{image.get_width()} {image.get_height()} {image.get_precision().value_nick}')\n"
        ) > 0);
        batch.close();

        const auto id = u"org.nanotank.ScanHandoffGimpFixture.desktop"_s;
        const auto folder = QFile::encodeName(receipt.path());
        QFile desktop(data.filePath(u"applications/"_s + id));
        QVERIFY(desktop.open(QIODevice::WriteOnly));
        const QByteArray entry = "[Desktop Entry]\nType=Application\nName=GIMP handoff fixture\nX-Flatpak=org.gimp.GIMP\n"
            "Exec=flatpak run \"--filesystem=" + folder + "\" \"--env=NANOSCAN_GIMP_RECEIPT=" + folder
            + "\" \"--env=GIMP3_DIRECTORY=" + folder + "/settings\" --command=gimp-3.2 --file-forwarding org.gimp.GIMP "
            "--no-interface --new-instance --quit --batch-interpreter=python-fu-eval "
            "\"--batch=exec(open(__import__('os').environ['NANOSCAN_GIMP_RECEIPT']+'/batch.py').read())\" @@u %U @@\n";
        QCOMPARE(desktop.write(entry), entry.size());
        desktop.close();
        ExternalApps::setConfiguredTarget({ExternalApps::Kind::Desktop, id});
        remember(u"test:0"_s);
        MainWindow window(nullptr, options());
        window.show();
        auto *scan = button(window, "startScan"_L1);
        auto *open = button(window, "openExternal"_L1);
        const auto *status = named<QLabel>(window, "scanStatus"_L1);
        QTRY_VERIFY_WITH_TIMEOUT(scan->isEnabled(), WaitMs);
        enter(named<QLineEdit>(window, "option-resolution"_L1), u"300"_s);
        QTRY_VERIFY_WITH_TIMEOUT(scan->isEnabled(), WaitMs);
        auto *passes = named<QComboBox>(window, "scanPasses"_L1);
        activate(passes, passes->findData(3));
        scan->click();
        QTRY_VERIFY_WITH_TIMEOUT(open->isEnabled(), WaitMs);
        const auto page = resultView(window)->page();
        QVERIFY(page && page->multiSampling());
        const auto &frame = page->image().frames.front();
        open->click();
        QTRY_COMPARE_WITH_TIMEOUT(status->text(), u"Scan sent to GIMP handoff fixture."_s, 15000);
        QFile loaded(receipt.filePath(u"loaded"_s));
        QTRY_VERIFY_WITH_TIMEOUT(loaded.exists(), 20000);
        QVERIFY(loaded.open(QIODevice::ReadOnly));
        QVERIFY(loaded.readAll().startsWith(QByteArray::number(frame.width) + ' '
                                            + QByteArray::number(frame.height()) + " u16"));
        window.close();
        QTRY_VERIFY(confirmation(window));
        decide(confirmation(window), true);
        QTRY_VERIFY_WITH_TIMEOUT(!window.isVisible(), WaitMs);
    }

    void coloredPreview_data()
    {
        QTest::addColumn<QByteArray>("scenario");
        QTest::addColumn<bool>("fast");
        QTest::addColumn<bool>("colored");
        QTest::newRow("fast-color") << QByteArray("virtual-preview-fast") << true << true;
        QTest::newRow("ordinary-color") << QByteArray("virtual-preview-color") << false << true;
        QTest::newRow("keep-gray") << QByteArray("virtual-preview-gray-only") << false << false;
    }

    void coloredPreview()
    {
        QFETCH(QByteArray, scenario);
        QFETCH(bool, fast);
        QFETCH(bool, colored);
        const Env preload("LD_PRELOAD", CAPTURE_FIXTURE);
        const Env fixture("NANOSCAN_CAPTURE_FIXTURE", scenario);
        remember(u"test:0"_s);
        QSettings().setValue(u"ScanPreview/resolution"_s, 80);
        QSettings().setValue(u"MainWindow/advancedExpanded"_s, true);
        const auto count = [&] { return QFileInfo(m_settings.filePath(u"preview-captures"_s)).size(); };
        const auto fastMark = m_settings.filePath(u"preview-fast-capture"_s);
        QFile::remove(fastMark);
        const auto before = count();
        QTranslator translator;
        QVERIFY(translator.load(QStringLiteral(GUI_TRANSLATION)));
        qApp->installTranslator(&translator);
        const auto removeTranslator = qScopeGuard([&] { qApp->removeTranslator(&translator); });
        MainWindow window(nullptr, options());
        window.show();
        auto *scan = button(window, "startScan"_L1);
        auto *start = button(window, "startPreview"_L1);
        auto *preview = qobject_cast<ScanView *>(named<QTabWidget>(window, "scanViews"_L1)->widget(0));
        auto *advanced = named<QToolButton>(window, "advancedSettings"_L1);
        auto *details = named<QFrame>(window, "advancedDetails"_L1);
        QVERIFY(!advanced->isChecked() && !details->isVisible());
        QTRY_VERIFY_WITH_TIMEOUT(scan->isEnabled() && named<QComboBox>(window, "option-mode"_L1), WaitMs);
        auto *mode = named<QComboBox>(window, "option-mode"_L1);
        const auto gray = choiceFor(mode, u"Gray"_s);
        QVERIFY(gray >= 0);
        activate(mode, gray);
        const auto modeValue = [&] {
            const auto *choice = named<QComboBox>(window, "option-mode"_L1);
            return choice ? choice->currentData().value<QJsonValue>().toString() : QString{};
        };
        QTRY_COMPARE_WITH_TIMEOUT(modeValue(), u"Gray"_s, WaitMs);
        QTRY_VERIFY_WITH_TIMEOUT(start->isEnabled(), WaitMs);
        auto *settings = openSettings(window);
        QVERIFY(settings);
        const auto *group = named<QGroupBox>(*settings, "scanPreviewSettings"_L1);
        QVERIFY(group && group->title() == u"Scanvorschau"_s);
        QCOMPARE(named<QDoubleSpinBox>(*group, "preview-resolution"_L1)->value(), 80);
        settings->reject();

        advanced->click();
        QVERIFY(details->isVisible());
        QTRY_VERIFY(named<QDoubleSpinBox>(*details, "safetyMargin"_L1)->isVisible());
        const auto labels = details->findChildren<QLabel *>();
        QVERIFY(std::ranges::any_of(labels, [](const auto *label) { return label->text() == u"Geometrie"_s; }));
        if (fast)
            QVERIFY(std::ranges::any_of(labels, [](const auto *label) { return label->text() == u"Modus"_s; }));
        const auto finalDepth = named<QComboBox>(window, "option-depth"_L1)->currentData().value<QJsonValue>();
        start->click();
        QTRY_VERIFY_WITH_TIMEOUT(preview->page() && scan->isEnabled(), WaitMs);
        const auto original = preview->page();
        QCOMPARE(original->image().geometry.xDpi, std::optional(80.0));
        QCOMPARE(original->image().frames.front().format, colored ? Capture::Format::Rgb : Capture::Format::Gray);
        if (fast)
            QCOMPARE(original->image().frames.front().depth, 8);
        QCOMPARE(QFileInfo::exists(fastMark), fast);
        QCOMPARE(count() - before, 1);
        QTRY_COMPARE_WITH_TIMEOUT(modeValue(), u"Gray"_s, WaitMs);
        QCOMPARE(named<QComboBox>(window, "option-depth"_L1)->currentData().value<QJsonValue>(), finalDepth);
        QCOMPARE(named<QLineEdit>(window, "option-resolution"_L1)->text().toDouble(), 50);

        if (colored) {
            const QRectF target(1, 2, 12, 14);
            QVERIFY(preview->restoreProfileArea(target));
            QCoreApplication::sendPostedEvents(nullptr, QEvent::MetaCall);
            mode = named<QComboBox>(window, "option-mode"_L1);
            const auto color = choiceFor(mode, u"Color"_s);
            QVERIFY(color >= 0);
            activate(mode, color);
            QTRY_COMPARE_WITH_TIMEOUT(modeValue(), u"Color"_s, WaitMs);
            QCOMPARE(preview->page(), original);
            QCOMPARE(preview->selection(), target);
            QVERIFY(preview->selectionCurrent());
            QCOMPARE(count() - before, 1);
        }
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
        const auto *details = named<QFrame>(window, "advancedDetails"_L1);
        QVERIFY(details && !details->isVisible() && details->frameShape() == QFrame::StyledPanel);
        QVERIFY(!named<QDoubleSpinBox>(window, "preview-resolution"_L1));
        QCOMPARE(previewDpi(window), std::optional(100.0));
        QVERIFY(named<QDoubleSpinBox>(*details, "safetyMargin"_L1));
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
        const QPointer<QDialog> settings = openSettings(window);
        QVERIFY(settings);
        auto *dpi = named<QDoubleSpinBox>(*settings, "preview-resolution"_L1);
        QVERIFY(dpi);
        enter(dpi->findChild<QLineEdit *>(), u"75"_s);
        if (settings)
            settings->reject();
        QCOMPARE(QSettings().value(u"ScanPreview/resolution"_s).toDouble(), 75);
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
        QCOMPARE(previewDpi(window), std::optional(75.0));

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

        QTRY_VERIFY_WITH_TIMEOUT(scan->isEnabled(), WaitMs);
        // The restored snapshot queues the option editor rebuild.
        QCoreApplication::sendPostedEvents(nullptr, QEvent::MetaCall);
        auto *source = named<QComboBox>(window, "option-source"_L1);
        QVERIFY(source && source->isEnabled());
        const auto feeder = choiceFor(source, u"Automatic Document Feeder"_s);
        QVERIFY(feeder >= 0);
        activate(source, feeder);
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

    void selectedAreaRasterShortfall_data()
    {
        QTest::addColumn<bool>("recoverable");
        QTest::newRow("recoverable") << true;
        QTest::newRow("still-clipped") << false;
    }

    void selectedAreaRasterShortfall()
    {
        QFETCH(bool, recoverable);
        const Env preload("LD_PRELOAD", CAPTURE_FIXTURE);
        const Env scenario("NANOSCAN_CAPTURE_FIXTURE", recoverable ? "virtual-area-short" : "virtual-area-clipped");
        remember(u"test:0"_s);
        MainWindow window(nullptr, options());
        window.show();
        auto *scan = button(window, "startScan"_L1);
        auto *previewButton = button(window, "startPreview"_L1);
        auto *preview = qobject_cast<ScanView *>(named<QTabWidget>(window, "scanViews"_L1)->widget(0));
        const auto *status = named<QLabel>(window, "scanStatus"_L1);
        QTRY_VERIFY_WITH_TIMEOUT(scan->isEnabled(), WaitMs);
        named<QToolButton>(window, "advancedSettings"_L1)->click();
        enter(named<QLineEdit>(window, "option-resolution"_L1), u"300"_s);
        QTRY_VERIFY_WITH_TIMEOUT(scan->isEnabled(), WaitMs);
        scan->click();
        QTRY_VERIFY_WITH_TIMEOUT(resultView(window)->page() && scan->isEnabled(), WaitMs);
        const auto previousPage = resultView(window)->page();
        QTRY_VERIFY_WITH_TIMEOUT(previewButton->isEnabled(), WaitMs);
        previewButton->click();
        QTRY_VERIFY_WITH_TIMEOUT(preview->page() && scan->isEnabled(), WaitMs);
        const QRectF target(0, 0, 121.01, 81.99);
        QVERIFY(preview->restoreProfileArea(target));

        const auto captures = [&] { return QFileInfo(m_settings.filePath(u"area-captures"_s)).size(); };
        const auto first = captures();
        scan->click();
        QTRY_COMPARE_WITH_TIMEOUT(status->text(), u"Correcting the scan area and scanning again…"_s, WaitMs);
        QTRY_VERIFY_WITH_TIMEOUT(scan->isEnabled() || confirmation(window), WaitMs);
        if (recoverable && confirmation(window))
            decide(confirmation(window), true);
        QVERIFY(!confirmation(window));
        QTRY_VERIFY_WITH_TIMEOUT(scan->isEnabled(), WaitMs);
        QCOMPARE(preview->selection(), target);
        QCOMPARE(named<QLineEdit>(window, "option-resolution"_L1)->text(), u"300"_s);
        QCOMPARE(named<QLineEdit>(window, "option-br-x"_L1)->text(), u"30"_s);
        QCOMPARE(named<QLineEdit>(window, "option-br-y"_L1)->text(), u"30"_s);
        QCOMPARE(captures() - first, 2);
        const auto &page = resultView(window)->page();
        if (recoverable) {
            QVERIFY2(page && page != previousPage, qPrintable(status->text()));
            const auto &image = page->image();
            QCOMPARE(image.geometry.xDpi, std::optional(300.0));
            const auto accepted = ScanGeometry::millimeters(image.geometry);
            QVERIFY(accepted.width() > 123);
            QVERIFY(accepted.height() > 83);
            QVERIFY(ScanGeometry::covers(accepted.intersected(ScanGeometry::mapRaster(image).area), target));

            auto *result = resultView(window);
            named<QAction>(*result, "togglePdfPages"_L1)->trigger();
            auto *pages = named<QListWidget>(*result, "pdfPageList"_L1);
            QCOMPARE(pages->count(), 1);
            for (int count = 2; count <= 3; ++count) {
                const auto before = captures();
                scan->click();
                QTRY_COMPARE_WITH_TIMEOUT(pages->count(), count, WaitMs);
                QTRY_VERIFY_WITH_TIMEOUT(scan->isEnabled(), WaitMs);
                QCOMPARE(captures() - before, 1);
                const auto &nextImage = result->page()->image();
                QCOMPARE(ScanGeometry::millimeters(nextImage.geometry), accepted);
                QVERIFY(ScanGeometry::covers(accepted.intersected(ScanGeometry::mapRaster(nextImage).area), target));
            }
            QCOMPARE(preview->selection(), target);
            QCOMPARE(named<QDoubleSpinBox>(window, "safetyMargin"_L1)->value(), 1.0);

            QTemporaryDir output(m_settings.path() + u"/repeated-area-pdf-XXXXXX"_s);
            QVERIFY(output.isValid());
            button(window, "saveResult"_L1)->click();
            auto *dialog = named<QDialog>(window, "saveScanDialog"_L1);
            QVERIFY(dialog && dialog->isVisible());
            named<QLineEdit>(*dialog, "exportFolder"_L1)->setText(output.path());
            named<QLineEdit>(*dialog, "exportName"_L1)->setText(u"selected-pages"_s);
            dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Save)->click();
            const auto *tabs = named<QTabWidget>(window, "scanViews"_L1);
            QTRY_COMPARE_WITH_TIMEOUT(tabs->tabText(1), u"PDF document (saved)"_s, WaitMs);
            const auto pdf = output.filePath(u"selected-pages.pdf"_s);
            QFile file(pdf);
            QVERIFY(file.open(QIODevice::ReadOnly));
            QVERIFY(file.readAll().contains("/Type /Pages /Count 3 /Kids"));
            const auto qpdf = QStandardPaths::findExecutable(u"qpdf"_s);
            if (!qpdf.isEmpty()) {
                QProcess check;
                auto environment = QProcessEnvironment::systemEnvironment();
                environment.remove(u"LD_PRELOAD"_s);
                check.setProcessEnvironment(environment);
                check.start(qpdf, {u"--check"_s, pdf});
                QVERIFY(check.waitForFinished(WaitMs));
                QCOMPARE(check.exitStatus(), QProcess::NormalExit);
                QCOMPARE(check.exitCode(), 0);
            }

            auto *mode = named<QComboBox>(window, "option-mode"_L1);
            const auto gray = choiceFor(mode, u"Gray"_s);
            QVERIFY(gray >= 0);
            activate(mode, gray);
            QTRY_VERIFY_WITH_TIMEOUT(scan->isEnabled(), WaitMs);
            const auto before = captures();
            scan->click();
            QTRY_COMPARE_WITH_TIMEOUT(pages->count(), 4, WaitMs);
            QCOMPARE(captures() - before, 2);
        } else {
            QCOMPARE(page, previousPage);
            QCOMPARE(status->text(), u"The delivered raster may cut off the selection. The previous image was kept."_s);
        }
        window.close();
        if (confirmation(window))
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

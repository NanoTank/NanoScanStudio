// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "scannersession.h"
#include "imageexport.h"

#include <QMainWindow>
#include <QPointer>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QFormLayout;
class QLabel;
class QMessageBox;
class QProgressBar;
class QPushButton;
class QSplitter;
class QTabWidget;
class QToolButton;
template <typename T> class QFutureWatcher;

#include <functional>

namespace NanoScanStudio {

class ScannerDialog;
class ScanView;
class SaveDialog;

class MainWindow final : public QMainWindow
{
    Q_OBJECT

public:
    explicit MainWindow(QWidget *parent = nullptr, ScannerController::Options options = {});
    ~MainWindow() override;

protected:
    void showEvent(QShowEvent *event) override;
    void closeEvent(QCloseEvent *event) override;

private:
    QWidget *createDeviceBar();
    QWidget *createSettingsPanel();
    QWidget *createScanBar();
    void rebuildPicker();
    void updateScannerUi();
    void updateAreaContext();
    void rebuildPreviewResolutions();
    QHash<QString, double> previewResolutions() const;
    void manageScanners();
    void offerResult();
    void discardResult();
    void saveResult();
    void finishExport();
    void setResultSaved(bool saved);
    void confirm(const QString &title, const QString &question, const QString &action,
                 std::function<void(bool)> done);

    ScannerSession m_scanners;
    QSplitter *m_workspace = nullptr;
    QToolButton *m_advanced = nullptr;
    QComboBox *m_picker = nullptr;
    QLabel *m_connection = nullptr;
    QLabel *m_scanStatus = nullptr;
    QProgressBar *m_progress = nullptr;
    QPushButton *m_preview = nullptr;
    QPushButton *m_scan = nullptr;
    QPushButton *m_cancel = nullptr;
    QPushButton *m_discard = nullptr;
    QPushButton *m_save = nullptr;
    QTabWidget *m_views = nullptr;
    ScanView *m_previewView = nullptr;
    QFormLayout *m_previewSettings = nullptr;
    QHash<QString, QWidget *> m_previewFields;
    QHash<QString, double> m_previewPreferences;
    QString m_previewDevice;
    QString m_areaSession;
    QJsonObject m_areaContext;
    QCheckBox *m_marginEnabled = nullptr;
    QDoubleSpinBox *m_margin = nullptr;
    ScanView *m_resultView = nullptr;
    QPointer<ScannerDialog> m_scannerDialog;
    QPointer<QMessageBox> m_confirmation;
    QPointer<SaveDialog> m_saveDialog;
    QFutureWatcher<ImageExport::Error> *m_export = nullptr;
    std::shared_ptr<ImageExport::Status> m_exportStatus;
    QTimer *m_exportProgress = nullptr;
    QString m_exportNotice;
    Capture::PageRef m_candidate;
    bool m_resultSaved = false;
    bool m_closeAfterExport = false;
    bool m_firstShow = true;
    bool m_closeApproved = false;
};

} // namespace NanoScanStudio

// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "scannercontroller.h"
#include "multiscan.h"

#include <QElapsedTimer>
#include <QHash>
#include <QList>
#include <QRectF>
#include <QSet>

namespace NanoScanStudio {

struct ScannerDevice
{
    QString id;
    QString name;
    QString source;
    QString defaultProfile;
    bool operator==(const ScannerDevice &) const = default;
};

// GUI-side routing and persistence. All backend operations belong to the controller.
class ScannerSession final : public QObject
{
    Q_OBJECT

public:
    explicit ScannerSession(ScannerController::Options options, QObject *parent = nullptr);
    ~ScannerSession() override;

    const QList<ScannerDevice> &known() const { return m_known; }
    const QList<ScannerDevice> &discovered() const { return m_discovered; }
    const QString &selected() const { return m_selected; }
    const QJsonObject &snapshot() const { return m_snapshot; }
    QString sessionId() const { return m_controller.sessionId(); }
    QString defaultProfile() const;
    QString connectionText() const;
    QString status() const;
    bool available() const;
    bool canScan() const;
    bool canPreview() const;
    bool areaOptionsUncertain() const { return m_areaOptionsUncertain; }
    bool canCancel() const;
    bool applyingProfile() const { return m_profileOptions.has_value(); }
    bool isCapturing() const { return m_capture.has_value() || m_areaScan.has_value() || m_multi.has_value(); }
    bool isSettled() const { return !m_multi && m_controller.isSettled(); }
    std::optional<Capture::Progress> progress() const;
    bool multiScanAvailable() const;
    int scanPasses() const { return m_scanPasses; }
    bool setScanPasses(int passes);
    enum class Recovery { Discard, UseSingle, Merge };
    void resolveMultiScan(Recovery action);

    void restoreConnection();
    void discover();
    void select(const QString &id);
    void add(const QString &id);
    void rename(const QString &id, const QString &name);
    void remove(const QString &id);
    void reconnect();
    void setDefaultProfile(const QString &profileId);
    void removeDefaultProfile(const QString &profileId);
    void changeOption(const Device::OptionReference &reference, Device::Action action,
                      const QJsonValue &value = QJsonValue::Undefined);
    void applyProfileOptions(QList<QJsonObject> options);
    void scan(QRectF selection = {}, double margin = 0);
    void scanFullFlatbed();
    void preview(const QHash<QString, double> &resolutions);
    void acceptCoverage(bool accepted);
    void cancel();
    void shutdown();

signals:
    void changed();
    void devicesChanged();
    void optionsChanged();
    void geometryChanged();
    void profileOptionsApplied(const QStringList &unmatched);
    void previewReady(const Capture::PageRef &page, bool restored);
    void coverageConfirmationRequested();
    void pageReady(const Capture::PageRef &page);
    void multiScanRecoveryRequested(const QString &reason, int available, int mergeCount);
    void settled();

private:
    enum class Task { None, Discover, Connect, RestoreSource, ReadOptions, WriteOption, ApplyProfile };
    void loadDevices();
    void saveDevices() const;
    void begin(Task task);
    void advance();
    void receiveDevice(quint32 request, const Device::Reply &reply);
    bool restoreSource(const QJsonObject &snapshot);
    void advanceProfileOptions();
    void finishProfileOptions();
    void receiveCapture(quint64 request, const Capture::Result &result);
    void beginAreaScan(bool preview, QRectF selection, double margin, const QHash<QString, double> &resolutions,
                       bool fullFlatbed = false);
    void advanceAreaScan();
    void receiveAreaOptions(const Device::Reply &reply);
    bool retryAreaCapture(QRectF coverage);
    bool writeAreaOption(const QJsonObject &option, const QJsonValue &value);
    void restoreAreaOptions();
    void restoreNextOption();
    void finishAreaScan(bool restored);
    void startMultiCapture();
    void validateMultiPass(const Device::Reply &reply);
    bool checkMultiPage(const Capture::Page &page) const;
    void finishMultiCapture(bool restored);
    void startMerge();
    void finishMerge(const MultiScan::Result &result);
    void offerMultiRecovery(const QString &reason, bool allowMerge);
    void clearMultiCapture();
    QString multiScanStatus() const;
    void updateMergeProgress();
    static bool supportsMultiScan(const QJsonObject &snapshot);
    void startCapture();
    void stopWhenClosed();
    void setSnapshot(const QJsonObject &snapshot);
    void workerChanged(ScannerController::State state);
    void deviceChanged(ScannerController::DeviceState state);
    QString workerError() const;
    QString deviceError(Device::Error error) const;
    QString captureError(Capture::Error error) const;

    ScannerController m_controller;
    QList<ScannerDevice> m_known;
    QList<ScannerDevice> m_discovered;
    QString m_selected;
    QString m_connected;
    QString m_notice;
    QJsonObject m_snapshot;
    QSet<QString> m_attemptedSources;
    struct ProfileOptions
    {
        QList<QJsonObject> options;
        qsizetype next = 0;
        bool edgesOrdered = false;
    };
    std::optional<ProfileOptions> m_profileOptions;
    Task m_task = Task::None;
    std::optional<quint32> m_request;
    std::optional<quint64> m_capture;
    struct AreaCorrection
    {
        QString device;
        QJsonObject options;
        QRectF selection;
        double margin;
        QRectF area;
    };
    std::optional<AreaCorrection> m_areaCorrection;
    struct AreaScan
    {
        enum class Stage { Reading, Preparing, Confirming, Capturing, CheckingPass, RestoreRead, Restoring };
        bool preview = false;
        bool cancelled = false;
        bool full = false;
        bool fullFlatbed = false;
        QRectF selection;
        QRectF planned;
        std::optional<QRectF> reusedArea;
        std::optional<QRectF> retryArea;
        double margin = 0;
        QHash<QString, double> resolutions;
        Capture::Geometry geometry;
        QJsonObject original;
        QJsonObject current;
        QHash<QString, QJsonObject> originalWritable;
        QSet<QString> requestedOptions;
        QSet<QString> changedOptions;
        QHash<QString, Device::Error> restoreErrors;
        QStringList restoreIssues;
        QString lastWrite;
        QHash<QString, int> attempts;
        QSet<QString> resolutionWrites;
        Stage stage = Stage::Reading;
        QString notice;
        Capture::PageRef page;
        int writes = 0;
    };
    std::optional<AreaScan> m_areaScan;
    struct MultiCapture
    {
        int requested;
        std::vector<Capture::PageRef> pages;
        QJsonObject settings;
        QElapsedTimer passClock;
        qint64 completedMilliseconds = 0;
        std::shared_ptr<MultiScan::Status> merge;
        QElapsedTimer mergeClock;
        int measuredMergeProgress = 0;
        int subset = 0;
        bool cancelled = false;
        bool awaitingDecision = false;
        int recoveryCount = 0;
    };
    std::optional<MultiCapture> m_multi;
    QTimer m_mergeTimer;
    int m_scanPasses = 1;
    std::optional<Capture::Progress> m_progress;
    bool m_closeForSwitch = false;
    bool m_restart = false;
    bool m_shuttingDown = false;
    bool m_closeRequested = false;
    bool m_areaOptionsUncertain = false;
    bool m_connectionProblem = false;
};

} // namespace NanoScanStudio

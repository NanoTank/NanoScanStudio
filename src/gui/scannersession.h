// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "scannercontroller.h"

#include <QList>

namespace NanoScanStudio {

struct ScannerDevice
{
    QString id;
    QString name;
    bool operator==(const ScannerDevice &) const = default;
};

// GUI-side routing and persistence. All backend operations belong to the controller.
class ScannerSession final : public QObject
{
    Q_OBJECT

public:
    explicit ScannerSession(ScannerController::Options options, QObject *parent = nullptr);

    const QList<ScannerDevice> &known() const { return m_known; }
    const QList<ScannerDevice> &discovered() const { return m_discovered; }
    const QString &selected() const { return m_selected; }
    const QJsonObject &snapshot() const { return m_snapshot; }
    QString sessionId() const { return m_controller.sessionId(); }
    QString connectionText() const;
    QString status() const;
    bool available() const;
    bool canScan() const;
    bool canCancel() const;
    bool isCapturing() const { return m_capture.has_value(); }
    bool isSettled() const { return m_controller.isSettled(); }
    std::optional<Capture::Progress> progress() const
    {
        return m_controller.captureState() == ScannerController::CaptureState::Acquiring ? m_progress : std::nullopt;
    }

    void restoreConnection();
    void discover();
    void select(const QString &id);
    void add(const QString &id);
    void rename(const QString &id, const QString &name);
    void remove(const QString &id);
    void reconnect();
    void changeOption(const Device::OptionReference &reference, Device::Action action,
                      const QJsonValue &value = QJsonValue::Undefined);
    void scan();
    void cancel();
    void shutdown();

signals:
    void changed();
    void devicesChanged();
    void optionsChanged();
    void pageReady(const Capture::PageRef &page);
    void settled();

private:
    enum class Task { None, Discover, Connect, ReadOptions, WriteOption };
    void loadDevices();
    void saveDevices() const;
    void begin(Task task);
    void advance();
    void receiveDevice(quint32 request, const Device::Reply &reply);
    void receiveCapture(quint64 request, const Capture::Result &result);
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
    Task m_task = Task::None;
    std::optional<quint32> m_request;
    std::optional<quint64> m_capture;
    std::optional<Capture::Progress> m_progress;
    bool m_closeForSwitch = false;
    bool m_restart = false;
    bool m_shuttingDown = false;
    bool m_connectionProblem = false;
};

} // namespace NanoScanStudio

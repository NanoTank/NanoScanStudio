// SPDX-License-Identifier: GPL-3.0-or-later
#include "scannersession.h"

#include "scangeometry.h"
#include "scanprofile.h"

#include <QJsonArray>
#include <QSettings>
#include <QStringList>
#include <QVariantMap>

#include <algorithm>
#include <utility>

namespace NanoScanStudio {
namespace {

using namespace Qt::StringLiterals;
using State = ScannerController::State;
using DeviceState = ScannerController::DeviceState;
using CaptureState = ScannerController::CaptureState;

auto findScanner(const QList<ScannerDevice> &devices, const QString &id)
{
    return std::ranges::find(devices, id, &ScannerDevice::id);
}

constexpr auto RegistryKey = "Scanners/registry"_L1;

} // namespace

ScannerSession::ScannerSession(ScannerController::Options options, QObject *parent)
    : QObject(parent), m_controller(std::move(options))
{
    loadDevices();
    connect(&m_controller, &ScannerController::stateChanged, this, &ScannerSession::workerChanged);
    connect(&m_controller, &ScannerController::deviceStateChanged, this, &ScannerSession::deviceChanged);
    connect(&m_controller, &ScannerController::deviceCompleted, this, &ScannerSession::receiveDevice);
    connect(&m_controller, &ScannerController::captureCompleted, this, &ScannerSession::receiveCapture);
    connect(&m_controller, &ScannerController::captureStateChanged, this, [this] { emit changed(); });
    connect(&m_controller, &ScannerController::captureProgress, this, [this](quint64 request, const auto &progress) {
        if (m_capture == request) {
            m_progress = progress;
            emit changed();
        }
    });
    connect(&m_controller, &ScannerController::workerExitUnconfirmed, this, [this] { emit changed(); });
    connect(&m_controller, &ScannerController::settled, this, [this] {
        emit changed();
        if (m_shuttingDown)
            emit settled();
        else
            QMetaObject::invokeMethod(this, &ScannerSession::advance, Qt::QueuedConnection);
    });
    m_mergeTimer.setInterval(25);
    connect(&m_mergeTimer, &QTimer::timeout, this, &ScannerSession::updateMergeProgress);
}

ScannerSession::~ScannerSession()
{
    if (m_multi && m_multi->merge)
        m_multi->merge->cancelled.store(true, std::memory_order_relaxed);
}

void ScannerSession::loadDevices()
{
    const auto registry = QSettings().value(RegistryKey).toMap();
    for (const auto &entry : registry.value(u"devices"_s).toList()) {
        const auto fields = entry.toMap();
        const auto id = fields.value(u"id"_s).toString();
        const auto name = fields.value(u"name"_s).toString().trimmed();
        if (Device::validDeviceId(id) && !name.isEmpty() && findScanner(m_known, id) == m_known.end())
            m_known.append({id, name, fields.value(u"source"_s).toString(), fields.value(u"defaultProfile"_s).toString()});
    }
    const auto id = registry.value(u"selected"_s).toString();
    if (findScanner(m_known, id) != m_known.end())
        m_selected = id;
}

void ScannerSession::saveDevices() const
{
    QVariantList devices;
    for (const auto &device : m_known) {
        QVariantMap fields{{u"id"_s, device.id}, {u"name"_s, device.name}, {u"source"_s, device.source}};
        if (!device.defaultProfile.isEmpty())
            fields.insert(u"defaultProfile"_s, device.defaultProfile);
        devices.append(fields);
    }
    QSettings().setValue(RegistryKey, QVariantMap{{u"devices"_s, devices}, {u"selected"_s, m_selected}});
}

QString ScannerSession::defaultProfile() const
{
    const auto found = findScanner(m_known, m_selected);
    return found == m_known.end() ? QString{} : found->defaultProfile;
}

void ScannerSession::setDefaultProfile(const QString &profileId)
{
    const auto found = std::ranges::find(m_known, m_selected, &ScannerDevice::id);
    if (found != m_known.end() && found->defaultProfile != profileId) {
        found->defaultProfile = profileId;
        saveDevices();
    }
}

void ScannerSession::removeDefaultProfile(const QString &profileId)
{
    bool changed = false;
    for (auto &device : m_known) {
        if (device.defaultProfile == profileId && !device.defaultProfile.isEmpty()) {
            device.defaultProfile.clear();
            changed = true;
        }
    }
    if (changed)
        saveDevices();
}

bool ScannerSession::available() const
{
    return !m_closeRequested && m_task == Task::None && !isCapturing()
        && (m_controller.isSettled() || m_controller.state() == State::Ready);
}

bool ScannerSession::canScan() const
{
    return available() && m_controller.state() == State::Ready && m_controller.deviceState() == DeviceState::Connected
        && !m_selected.isEmpty() && m_connected == m_selected && !m_snapshot.isEmpty();
}

bool ScannerSession::canPreview() const
{
    return canScan() && ScanGeometry::flatbed(m_snapshot) && ScanGeometry::bounds(m_snapshot).isValid();
}

bool ScannerSession::canCancel() const
{
    if (m_multi)
        return !m_closeRequested && !m_multi->cancelled && !m_multi->awaitingDecision;
    if (m_areaScan && (!m_capture || m_controller.captureState() == CaptureState::Idle)) {
        using Stage = AreaScan::Stage;
        return !m_closeRequested && !m_areaScan->cancelled
            && (m_areaScan->stage == Stage::Reading || m_areaScan->stage == Stage::Preparing);
    }
    return !m_closeRequested && m_capture && m_controller.state() == State::Ready
        && m_controller.captureState() != CaptureState::Idle && m_controller.captureState() != CaptureState::Cancelling;
}

void ScannerSession::restoreConnection()
{
    if (available() && !m_selected.isEmpty())
        begin(Task::Connect);
}

void ScannerSession::discover()
{
    if (!available())
        return;
    m_discovered.clear();
    begin(Task::Discover);
    emit devicesChanged();
}

void ScannerSession::select(const QString &id)
{
    if (!available() || (id.isEmpty() ? m_selected.isEmpty() : findScanner(m_known, id) == m_known.end()))
        return;
    if (id == m_selected) {
        if (!canScan())
            reconnect();
        return;
    }
    m_selected = id;
    saveDevices();
    setSnapshot({});
    begin(Task::Connect);
    emit devicesChanged();
}

void ScannerSession::add(const QString &id)
{
    if (!available() || findScanner(m_known, id) != m_known.end())
        return;
    const auto device = findScanner(m_discovered, id);
    if (device == m_discovered.end())
        return;
    m_known.append(*device);
    select(id);
}

void ScannerSession::rename(const QString &id, const QString &name)
{
    auto found = std::ranges::find(m_known, id, &ScannerDevice::id);
    const auto trimmed = name.trimmed();
    if (found == m_known.end() || trimmed.isEmpty())
        return;
    found->name = trimmed;
    saveDevices();
    emit devicesChanged();
}

void ScannerSession::remove(const QString &id)
{
    if (!available())
        return;
    auto found = std::ranges::find(m_known, id, &ScannerDevice::id);
    if (found == m_known.end())
        return;
    m_known.erase(found);
    if (id == m_selected) {
        select({});
    } else {
        saveDevices();
        emit devicesChanged();
        emit changed();
    }
}

void ScannerSession::reconnect()
{
    if (!available() || m_selected.isEmpty())
        return;
    setSnapshot({});
    m_connectionProblem = false;
    m_notice.clear();
    m_task = Task::Connect;
    if (!m_controller.isSettled()) {
        m_restart = true;
        m_controller.stop();
    }
    advance();
    emit changed();
}

void ScannerSession::begin(Task task)
{
    m_notice.clear();
    m_connectionProblem = false;
    m_task = task;
    advance();
    emit changed();
}

void ScannerSession::advance()
{
    if (m_shuttingDown || m_task == Task::None || m_request)
        return;
    if (m_restart) {
        if (!m_controller.isSettled())
            return;
        m_restart = false;
    }
    if (m_task == Task::Connect && m_selected.isEmpty() && m_controller.deviceState() != DeviceState::Connected) {
        m_task = Task::None;
        emit changed();
        return;
    }
    if (m_controller.state() != State::Ready) {
        if (m_controller.isSettled())
            m_controller.start();
        return;
    }

    switch (m_task) {
    case Task::Discover:
        m_request = m_controller.discoverDevices();
        break;
    case Task::Connect:
        m_closeForSwitch = m_controller.deviceState() == DeviceState::Connected;
        m_request = m_closeForSwitch ? m_controller.closeDevice() : m_controller.openDevice(m_selected);
        break;
    case Task::ReadOptions:
        m_request = m_controller.listOptions();
        break;
    case Task::RestoreSource:
    case Task::ApplyProfile:
    case Task::WriteOption:
    case Task::None:
        return;
    }
    if (!m_request && m_controller.state() == State::Ready) {
        m_notice = tr("The scanner service could not accept the request.");
        m_task = Task::None;
    }
    emit changed();
}

void ScannerSession::changeOption(const Device::OptionReference &reference, Device::Action action,
                                  const QJsonValue &value)
{
    if (!canScan() || reference.session != sessionId() || reference.generation != m_snapshot.value("generation"_L1).toInt())
        return;
    m_task = Task::WriteOption;
    m_notice.clear();
    m_request = m_controller.setOption(reference, action, value);
    if (!m_request) {
        m_task = Task::None;
        if (m_controller.state() == State::Ready)
            m_notice = tr("The scanner service could not accept the setting.");
    }
    emit changed();
}

void ScannerSession::applyProfileOptions(QList<QJsonObject> options)
{
    if (!canScan())
        return;
    m_profileOptions = ProfileOptions{std::move(options)};
    m_task = Task::ApplyProfile;
    m_notice.clear();
    emit changed();
    advanceProfileOptions();
}

void ScannerSession::advanceProfileOptions()
{
    const auto &snapshot = m_snapshot;
    auto &profile = *m_profileOptions;
    while (!snapshot.isEmpty() && profile.next < profile.options.size()) {
        if (!profile.edgesOrdered && ScanProfiles::isEdge(profile.options.at(profile.next))) {
            ScanProfiles::orderEdges(profile.options, profile.next, snapshot);
            profile.edgesOrdered = true;
        }
        const auto &saved = profile.options.at(profile.next++);
        const auto name = saved.value("name"_L1).toString().toLatin1();
        const auto current = ScanGeometry::option(snapshot, QLatin1StringView(name));
        const auto request = ScanProfiles::requestedValue(saved, current);
        if (request == current.value("value"_L1) || !ScanProfiles::accepts(current, request))
            continue;
        const Device::OptionReference ref{sessionId(), snapshot.value("generation"_L1).toInt(),
                                           current.value("index"_L1).toInt()};
        m_request = m_controller.setOption(ref, Device::Action::Value, request);
        if (m_request)
            return;
        if (m_controller.state() != State::Ready)
            break;
    }
    finishProfileOptions();
}

void ScannerSession::finishProfileOptions()
{
    if (!m_profileOptions)
        return;
    QStringList unmatched;
    for (const auto &saved : std::as_const(m_profileOptions->options)) {
        const auto name = saved.value("name"_L1).toString();
        const auto current = ScanGeometry::option(m_snapshot, QLatin1StringView(name.toLatin1()));
        const auto requested = ScanProfiles::requestedValue(saved, current);
        if (requested.isUndefined() || requested != current.value("value"_L1)) {
            const auto title = saved.value("title"_L1).toString();
            unmatched.append(title.isEmpty() ? name : title);
        }
    }
    m_profileOptions.reset();
    m_task = Task::None;
    emit profileOptionsApplied(unmatched);
    emit changed();
}

bool ScannerSession::restoreSource(const QJsonObject &snapshot)
{
    const auto source = ScanGeometry::option(snapshot, "source"_L1);
    if (!source.value("active"_L1).toBool() || !source.value("writable"_L1).toBool()
        || source.value("type"_L1).toString() != "string"_L1)
        return false;
    const auto constraint = source.value("constraint"_L1).toObject();
    QStringList choices;
    if (constraint.value("kind"_L1).toString() == "strings"_L1) {
        for (const auto &entry : constraint.value("values"_L1).toArray())
            if (const auto value = entry.toString(); !value.isEmpty())
                choices.append(value);
    }

    const auto current = source.value("value"_L1).toString();
    const auto scanner = findScanner(m_known, m_connected);
    QStringList candidates;
    if (scanner != m_known.end() && (choices.isEmpty() || choices.contains(scanner->source)))
        candidates.append(scanner->source);
    for (const auto &value : std::as_const(choices))
        if (ScanGeometry::isFlatbedSource(value))
            candidates.append(value);
    if (choices.isEmpty() || choices.contains(current))
        candidates.append(current);
    candidates.append(choices);
    for (const auto &value : std::as_const(candidates)) {
        if (value.isEmpty() || m_attemptedSources.contains(value))
            continue;
        if (value == current)
            break;
        m_attemptedSources.insert(value);
        const Device::OptionReference ref{sessionId(), snapshot.value("generation"_L1).toInt(),
                                           source.value("index"_L1).toInt()};
        m_task = Task::RestoreSource;
        m_request = m_controller.setOption(ref, Device::Action::Value, value);
        if (m_request)
            return true;
        m_task = Task::None;
        break;
    }
    return false;
}

void ScannerSession::receiveDevice(quint32 request, const Device::Reply &reply)
{
    if (m_shuttingDown || m_request != request)
        return;
    m_request.reset();
    if (m_areaScan) {
        receiveAreaOptions(reply);
        emit changed();
        return;
    }
    if (m_task == Task::ApplyProfile) {
        setSnapshot(reply.connected && reply.data.contains("options"_L1) ? reply.data : QJsonObject{});
        advanceProfileOptions();
        return;
    }
    const auto task = std::exchange(m_task, Task::None);
    const auto error = reply.error;
    if (error != Device::Error::None)
        m_notice = deviceError(error);

    if (task == Task::Discover) {
        for (const auto &entry : reply.data.value("devices"_L1).toArray()) {
            const auto device = entry.toObject();
            const auto type = device.value("type"_L1).toString();
            if (type.contains("camera"_L1, Qt::CaseInsensitive) || type.contains("video"_L1, Qt::CaseInsensitive))
                continue;
            const auto id = device.value("id"_L1).toString();
            if (findScanner(m_discovered, id) != m_discovered.end())
                continue;
            auto name = (device.value("vendor"_L1).toString() + u' ' + device.value("model"_L1).toString()).simplified();
            m_discovered.append({id, name.isEmpty() ? tr("Scanner") : name, {}, {}});
        }
        if (error == Device::Error::None)
            m_notice = m_discovered.isEmpty() ? tr("No scanners found.") : tr("Search complete. Select a scanner to add.");
        emit devicesChanged();
    } else if (task == Task::Connect) {
        if (error == Device::Error::None && m_closeForSwitch && !m_selected.isEmpty()) {
            m_task = Task::Connect;
            advance();
            return;
        }
        m_connectionProblem = error != Device::Error::None;
        if (error == Device::Error::None && reply.connected) {
            m_connected = m_selected;
            m_areaOptionsUncertain = false;
            m_attemptedSources.clear();
            if (!restoreSource(reply.data) && m_controller.state() == State::Ready)
                setSnapshot(reply.data);
        }
    } else if (task == Task::RestoreSource) {
        if (reply.connected && reply.data.contains("options"_L1)) {
            if (error != Device::Error::None && restoreSource(reply.data)) {
                emit changed();
                return;
            }
            if (error == Device::Error::None)
                m_notice.clear();
            if (m_controller.state() == State::Ready)
                setSnapshot(reply.data);
        } else if (reply.connected && m_controller.state() == State::Ready) {
            m_task = Task::ReadOptions;
            advance();
            return;
        }
    } else {
        const auto mutation = reply.data.value("change"_L1).toObject();
        const auto accepted = mutation.value("accepted"_L1);
        if (error == Device::Error::None && (mutation.value("inexact"_L1).toBool()
            || (!accepted.isUndefined() && mutation.contains("requested"_L1) && accepted != mutation.value("requested"_L1)))) {
            m_notice = tr("The scanner adjusted the setting. The accepted value is shown.");
        }
        if (mutation.contains("refresh-error"_L1))
            m_notice = tr("Scanner settings could not be read back. Reconnect to refresh them.");

        const bool hasSnapshot = reply.data.contains("options"_L1);
        const auto index = mutation.value("index"_L1).toInt(-1);
        const auto records = m_snapshot.value("options"_L1).toArray();
        const auto name = index >= 0 && index < records.size()
            ? records.at(index).toObject().value("name"_L1).toString() : QString{};
        if (task == Task::WriteOption && error == Device::Error::None && name == "source"_L1
            && !accepted.toString().isEmpty()) {
            auto scanner = std::ranges::find(m_known, m_connected, &ScannerDevice::id);
            if (scanner != m_known.end()) {
                scanner->source = accepted.toString();
                saveDevices();
            }
        }
        const bool geometryMayChange = mutation.value("reload-params"_L1).toBool()
            && name != "resolution"_L1 && name != "x-resolution"_L1 && name != "y-resolution"_L1
            && name != "mode"_L1 && name != "depth"_L1;

        setSnapshot(hasSnapshot ? reply.data : QJsonObject{});
        if (geometryMayChange)
            emit geometryChanged();
        if (task == Task::WriteOption && reply.connected && !hasSnapshot && !mutation.contains("refresh-error"_L1)) {
            m_task = Task::ReadOptions;
            advance();
            return;
        }
    }
    emit changed();
}

void ScannerSession::scan(QRectF selection, double margin)
{
    if (!canScan())
        return;
    if (m_scanPasses > 1 && multiScanAvailable() && (!selection.isValid() || !m_areaOptionsUncertain)) {
        startMultiCapture();
        beginAreaScan(false, selection, margin, {});
    } else if (!selection.isValid())
        startCapture();
    else if (!m_areaOptionsUncertain)
        beginAreaScan(false, selection, margin, {});
}

void ScannerSession::scanFullFlatbed()
{
    if (canPreview()) {
        if (m_scanPasses > 1 && multiScanAvailable())
            startMultiCapture();
        beginAreaScan(false, {}, 0, {}, true);
    }
}

void ScannerSession::preview(const QHash<QString, double> &resolutions)
{
    if (canPreview())
        beginAreaScan(true, {}, 0, resolutions);
}

void ScannerSession::startCapture()
{
    m_notice.clear();
    m_progress.reset();
    if (m_multi)
        m_multi->passClock.start();
    m_capture = m_controller.capture();
    if (!m_capture && m_controller.state() == State::Ready)
        m_notice = tr("The scanner service could not start the scan.");
    emit changed();
}

void ScannerSession::cancel()
{
    if (!canCancel())
        return;
    if (m_multi) {
        m_multi->cancelled = true;
        if (m_multi->merge)
            m_multi->merge->cancelled.store(true, std::memory_order_relaxed);
    }
    if (m_areaScan)
        m_areaScan->cancelled = true;
    if (m_capture)
        m_controller.cancelCapture();
    emit changed();
}

void ScannerSession::receiveCapture(quint64 request, const Capture::Result &result)
{
    if (m_capture != request)
        return;
    m_capture.reset();
    m_progress.reset();
    if (m_shuttingDown)
        return;
    if (m_areaScan) {
        auto &scan = *m_areaScan;
        if (!result.page || scan.cancelled) {
            scan.notice = captureError(scan.cancelled ? Capture::Error::Cancelled : result.problem.error);
        } else {
            const auto &image = result.page->image();
            const auto accepted = ScanGeometry::millimeters(image.geometry);
            const auto raster = ScanGeometry::mapRaster(image);
            const auto coverage = accepted.intersected(raster.area);
            const auto started = image.startedGeometry.value_or(Capture::Geometry{});
            const bool wrongDpi = scan.geometry.xDpi != image.geometry.xDpi || scan.geometry.yDpi != image.geometry.yDpi
                || (started.xDpi && started.xDpi != scan.geometry.xDpi)
                || (started.yDpi && started.yDpi != scan.geometry.yDpi);
            if (wrongDpi) {
                if (scan.reusedArea)
                    m_areaCorrection.reset();
                scan.notice = tr("The scanner reported a different resolution during capture. The previous image was kept.");
            } else if (scan.selection.isValid() && !ScanGeometry::covers(coverage, scan.selection)) {
                // Learn again from the original area after a stale correction.
                // This prevents a sequence of scans growing the saved area.
                if (scan.reusedArea)
                    m_areaCorrection.reset();
                if ((!m_multi || m_multi->pages.empty()) && raster.approximate
                    && scan.geometry == image.geometry && retryAreaCapture(coverage))
                    return;
                scan.notice = tr("The delivered raster may cut off the selection. The previous image was kept.");
            } else if (m_multi && !checkMultiPage(*result.page)) {
                scan.notice = tr("The scanner delivered incompatible data during the multi-scan.");
            } else {
                scan.page = result.page;
                scan.notice = scan.preview ? tr("Preview complete.") : tr("Scan complete.");
                if (scan.preview && !raster.area.isValid())
                    scan.notice = tr("Preview complete. The raster does not provide a reliable physical scale.");
                else if (raster.approximate)
                    scan.notice += u' ' + tr("The raster size differs from the reported area. Physical coverage is approximate.");
                if (scan.selection.isValid() && !ScanGeometry::covers(coverage, scan.planned))
                    scan.notice += u' ' + tr("The delivered raster reduced the requested safety margin.");
                if (m_multi) {
                    scan.stage = AreaScan::Stage::CheckingPass;
                    m_request = m_controller.listOptions();
                    if (m_request) {
                        emit changed();
                        return;
                    }
                    scan.notice = tr("The scanner settings could not be confirmed for all passes.");
                }
            }
        }
        restoreAreaOptions();
        return;
    }
    if (result.page) {
        m_notice = tr("Scan complete.");
        emit pageReady(result.page);
    } else {
        m_notice = captureError(result.problem.error);
    }
    emit changed();
}

void ScannerSession::shutdown()
{
    if (m_closeRequested)
        return;
    m_closeRequested = true;
    if (m_multi) {
        m_multi->cancelled = true;
        if (m_multi->merge) {
            m_multi->merge->cancelled.store(true, std::memory_order_relaxed);
            emit changed();
            return;
        }
        if (!m_areaScan)
            m_multi.reset();
    }
    if (m_areaScan) {
        m_areaScan->cancelled = true;
        if (m_capture)
            m_controller.cancelCapture();
        else if (!m_request)
            restoreAreaOptions();
        emit changed();
        return;
    }
    stopWhenClosed();
}

void ScannerSession::stopWhenClosed()
{
    m_shuttingDown = true;
    m_request.reset();
    m_profileOptions.reset();
    m_task = Task::None;
    if (m_controller.isSettled())
        emit settled();
    else
        m_controller.stop();
    emit changed();
}

void ScannerSession::setSnapshot(const QJsonObject &snapshot)
{
    if (snapshot.isEmpty())
        m_areaCorrection.reset();
    if (m_snapshot == snapshot)
        return;
    m_snapshot = snapshot;
    if (!multiScanAvailable())
        m_scanPasses = 1;
    emit optionsChanged();
}

void ScannerSession::workerChanged(State state)
{
    if (state == State::Failed) {
        m_request.reset();
        m_connected.clear();
        setSnapshot({});
        m_connectionProblem = true;
        m_notice = workerError();
        if (!m_restart)
            m_task = Task::None;
        if (m_profileOptions)
            QMetaObject::invokeMethod(this, &ScannerSession::finishProfileOptions, Qt::QueuedConnection);
        if (m_areaScan && !m_capture) {
            // A transport failure can be emitted synchronously by an option
            // write. Let that call finish before releasing the transaction.
            QMetaObject::invokeMethod(this, [this] {
                if (m_areaScan && !m_capture && m_controller.state() == State::Failed) {
                    m_areaScan->current = {};
                    m_areaScan->notice = workerError();
                    finishAreaScan(m_areaScan->stage == AreaScan::Stage::Reading);
                }
            }, Qt::QueuedConnection);
        }
    } else if (state == State::Ready) {
        QMetaObject::invokeMethod(this, &ScannerSession::advance, Qt::QueuedConnection);
    }
    emit changed();
}

void ScannerSession::deviceChanged(DeviceState state)
{
    if (state == DeviceState::Disconnected || state == DeviceState::Closing) {
        m_connected.clear();
        setSnapshot({});
    }
    emit changed();
}

QString ScannerSession::connectionText() const
{
    if (m_closeRequested || m_restart)
        return tr("Disconnecting…");
    if (m_task == Task::Discover)
        return tr("Searching…");
    switch (m_controller.deviceState()) {
    case DeviceState::Connecting: return tr("Connecting…");
    case DeviceState::InitializingOptions: return tr("Reading settings…");
    case DeviceState::Connected:
        if (m_connected == m_selected && !m_selected.isEmpty())
            return tr("Connected");
        break;
    case DeviceState::Closing: return tr("Disconnecting…");
    case DeviceState::Disconnected: break;
    }
    if (m_task == Task::Connect)
        return tr("Connecting…");
    return m_connectionProblem ? tr("Connection failed") : tr("Disconnected");
}

QString ScannerSession::status() const
{
    if (m_controller.isWorkerExitUnconfirmed())
        return tr("Waiting for the scanner driver to stop.");
    if (m_shuttingDown)
        return tr("Closing scanner connection…");
    if (m_multi && !m_multi->awaitingDecision)
        return multiScanStatus();
    const bool retrying = m_areaScan && m_areaScan->retryArea.has_value();
    if (m_capture) {
        switch (m_controller.captureState()) {
        case CaptureState::Preparing:
        case CaptureState::Acquiring:
            if (retrying)
                return tr("Correcting the scan area and scanning again…");
            return m_controller.captureState() == CaptureState::Preparing ? tr("Preparing scan…") : tr("Scanning…");
        case CaptureState::Validating: return tr("Validating scan…");
        case CaptureState::Cancelling: return tr("Cancelling scan…");
        case CaptureState::Idle: break;
        }
    }
    if (m_areaScan) {
        using Stage = AreaScan::Stage;
        switch (m_areaScan->stage) {
        case Stage::Reading:
        case Stage::Preparing:
            if (m_areaScan->cancelled)
                return tr("Cancelling scan…");
            return retrying ? tr("Correcting the scan area and scanning again…") : tr("Checking scan area and resolution…");
        case Stage::Confirming: return tr("Waiting for scan area confirmation…");
        case Stage::RestoreRead:
        case Stage::Restoring: return tr("Restoring scanner settings…");
        case Stage::CheckingPass:
        case Stage::Capturing: break;
        }
    }
    switch (m_task) {
    case Task::Discover: return tr("Searching for scanners…");
    case Task::Connect:
        if (m_controller.deviceState() == DeviceState::InitializingOptions)
            return tr("Reading scanner settings…");
        return m_selected.isEmpty() ? tr("Disconnecting scanner…") : tr("Opening scanner…");
    case Task::ReadOptions: return tr("Reading scanner settings…");
    case Task::RestoreSource: return tr("Restoring scan source…");
    case Task::WriteOption: return tr("Applying scanner setting…");
    case Task::ApplyProfile: return tr("Applying scan profile…");
    case Task::None: break;
    }
    if (!m_notice.isEmpty())
        return m_notice;
    if (m_known.isEmpty())
        return tr("Use Manage scanners to add your first scanner.");
    return canScan() ? tr("Ready to scan.") : tr("Select a scanner or reconnect in Manage scanners.");
}

QString ScannerSession::workerError() const
{
    using Failure = ScannerController::Failure;
    switch (m_controller.failure()) {
    case Failure::StartFailed: return tr("The scanner worker could not start.");
    case Failure::ConnectionTimeout: return tr("The scanner did not respond in time.");
    case Failure::InitializationTimeout:
    case Failure::DeviceOperationTimeout: return tr("The scanner did not respond while reading or applying settings.");
    case Failure::CaptureTimeout: return tr("The scan timed out.");
    case Failure::CancellationTimeout:
    case Failure::ShutdownTimeout: return tr("The scanner worker had to be stopped. Reconnect before scanning.");
    case Failure::UnsupportedVersion: return tr("The scanner worker uses an incompatible protocol.");
    case Failure::ResourceLimit: return tr("The scanner service exceeded a resource limit.");
    default: return tr("Communication with the scanner worker ended. Reconnect to continue.");
    }
}

QString ScannerSession::deviceError(Device::Error error) const
{
    using Error = Device::Error;
    switch (error) {
    case Error::BackendUnavailable: return tr("The scanner backend could not start.");
    case Error::DeviceUnavailable:
    case Error::NoDevice: return tr("The scanner is unavailable. Check its connection and reconnect.");
    case Error::Busy: return tr("The scanner is busy.");
    case Error::AccessDenied: return tr("Access to the scanner was denied.");
    case Error::InvalidValue: return tr("The scanner rejected the requested value.");
    case Error::StaleGeneration: return tr("Scanner settings changed. Check the refreshed values.");
    case Error::InvalidOption:
    case Error::Inactive:
    case Error::ReadOnly:
    case Error::Unsupported: return tr("This operation is unavailable on the scanner.");
    case Error::ResourceLimit: return tr("The scanner settings exceed a resource limit.");
    default: return tr("The scanner could not complete the request.");
    }
}

QString ScannerSession::captureError(Capture::Error error) const
{
    using Error = Capture::Error;
    switch (error) {
    case Error::Cancelled: return m_controller.state() == State::Failed ? workerError() : tr("Scan cancelled.");
    case Error::Timeout: return tr("The scan timed out.");
    case Error::Interrupted: return m_controller.state() == State::Failed ? workerError() : tr("The scan was interrupted.");
    case Error::InvalidData: return tr("The scanner returned incomplete or invalid image data.");
    case Error::NoDevice: return tr("The scanner is disconnected.");
    case Error::Backend: return tr("The scanner could not finish the scan.");
    case Error::ResourceLimit: return tr("The scan exceeded a resource limit.");
    case Error::NoSpace:
    case Error::Quota: return tr("There is not enough space for the scan.");
    case Error::Storage:
    case Error::ShortWrite: return tr("The scan could not be written to the private job store.");
    default: return tr("The scan could not be completed.");
    }
}

} // namespace NanoScanStudio

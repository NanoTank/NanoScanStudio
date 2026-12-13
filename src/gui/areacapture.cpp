// SPDX-License-Identifier: GPL-3.0-or-later
#include "scannersession.h"

#include "scangeometry.h"

#include <QJsonArray>

#include <algorithm>
#include <cmath>
#include <utility>

namespace NanoScanStudio {
namespace {

using namespace Qt::StringLiterals;
using namespace ScanGeometry;
using State = ScannerController::State;
using DeviceState = ScannerController::DeviceState;

bool sameOption(const QJsonObject &original, const QJsonObject &current)
{
    for (const auto key : {"type"_L1, "unit"_L1, "size"_L1}) {
        if (original.value(key) != current.value(key))
            return false;
    }
    return true;
}

constexpr int MaxWrites = 96;

} // namespace

void ScannerSession::beginAreaScan(bool preview, QRectF selection, double margin,
                                   const QHash<QString, double> &resolutions)
{
    m_notice.clear();
    m_areaScan.emplace();
    auto &scan = *m_areaScan;
    scan.preview = preview;
    scan.selection = selection;
    scan.margin = margin;
    scan.resolutions = resolutions;
    m_request = m_controller.listOptions();
    if (!m_request && m_areaScan) {
        scan.notice = tr("The scanner settings could not be read.");
        finishAreaScan(true);
    }
    emit changed();
}

bool ScannerSession::writeAreaOption(const QJsonObject &option, const QJsonValue &value)
{
    auto &scan = *m_areaScan;
    ++scan.writes;
    const auto name = option.value("name"_L1).toString();
    ++scan.attempts[name];
    m_request = m_controller.setOption({sessionId(), scan.current.value("generation"_L1).toInt(),
                                        option.value("index"_L1).toInt()}, Device::Action::Value, value);
    return m_request.has_value();
}

void ScannerSession::receiveAreaOptions(const Device::Reply &reply)
{
    auto &scan = *m_areaScan;
    using Stage = AreaScan::Stage;
    scan.current = reply.data.contains("options"_L1) ? reply.data : QJsonObject{};
    if (scan.stage == Stage::RestoreRead || scan.stage == Stage::Restoring) {
        if (scan.current.isEmpty()) {
            if (scan.stage == Stage::Restoring && reply.connected) {
                scan.stage = Stage::RestoreRead;
                m_request = m_controller.listOptions();
                if (m_request)
                    return;
            }
            finishAreaScan(false);
        } else {
            scan.stage = Stage::Restoring;
            restoreNextOption();
        }
        return;
    }
    if (scan.stage == Stage::Reading) {
        if (scan.current.isEmpty()) {
            scan.notice = tr("The scanner settings could not be read.");
            finishAreaScan(true);
            return;
        }
        scan.original = scan.current;
        scan.stage = Stage::Preparing;
        if (coordinateContext(m_snapshot) != coordinateContext(scan.current)
            || reported(m_snapshot).xDpi != reported(scan.current).xDpi
            || reported(m_snapshot).yDpi != reported(scan.current).yDpi) {
            scan.notice = tr("Scanner geometry or resolution changed. Check the refreshed settings before scanning.");
            finishAreaScan(true);
            return;
        }
    }
    if (scan.cancelled) {
        scan.notice = tr("Scan cancelled.");
        restoreAreaOptions();
    } else if (reply.error != Device::Error::None || scan.current.isEmpty()) {
        // The reply includes read-back even when a write was rejected. An
        // alternative edge order or the full area can still cover the target.
        if (scan.current.isEmpty() || !reply.connected) {
            scan.notice = tr("The scanner could not apply the scan settings.");
            restoreAreaOptions();
        } else {
            advanceAreaScan();
        }
    } else {
        advanceAreaScan();
    }
}

void ScannerSession::advanceAreaScan()
{
    auto &scan = *m_areaScan;
    const auto fail = [this, &scan](const QString &message) {
        scan.notice = message;
        restoreAreaOptions();
    };
    if (scan.writes >= MaxWrites) {
        fail(tr("The scanner settings did not settle. Check the scanner options."));
        return;
    }
    if (scan.preview) {
        // Use normal acquisition mode. SANE's speed hint permits an implicit
        // resolution override and can bypass the user's chosen DPI.
        const auto hint = option(scan.current, "preview"_L1);
        if (hint.value("value"_L1).toBool()) {
            if (hint.value("writable"_L1).toBool() && scan.attempts.value(u"preview"_s) == 0
                && writeAreaOption(hint, false))
                return;
            fail(tr("The scanner could not leave its automatic preview mode."));
            return;
        }
        if (!flatbed(scan.current)) {
            fail(tr("Select the flatbed source to make a preview."));
            return;
        }
        for (const auto &control : resolutionControls(scan.current)) {
            if (!control.writable())
                continue;
            const auto name = control.descriptor.value("name"_L1).toString();
            const auto requested = scan.resolutions.constFind(name);
            const auto target = resolutionWord(control, requested == scan.resolutions.cend() ? 100 : *requested);
            if ((requested != scan.resolutions.cend() && std::abs(target / control.scale() - *requested) > Epsilon)
                || target <= 0) {
                fail(tr("The chosen preview resolution is no longer available. Check the preview settings."));
                return;
            }
            if (control.value() == target)
                continue;
            if (scan.resolutionWrites.contains(name)) {
                fail(tr("The scanner did not accept the chosen preview resolution."));
                return;
            }
            scan.resolutionWrites.insert(name);
            if (writeAreaOption(control.descriptor, target))
                return;
            fail(tr("The scanner could not set the preview resolution."));
            return;
        }
    }

    if (scan.preview) {
        for (auto it = scan.resolutions.cbegin(); it != scan.resolutions.cend(); ++it) {
            const auto name = it.key().toLatin1();
            const WordOption control{option(scan.current, QLatin1StringView(name))};
            if (!control.valid() || control.unit() != "dpi"_L1
                || std::abs(control.value() / control.scale() - it.value()) > Epsilon) {
                fail(tr("The scanner did not accept the chosen preview resolution."));
                return;
            }
        }
    }

    const auto full = bounds(scan.current);
    const auto geometry = reported(scan.current);
    const auto accepted = millimeters(geometry);
    if (!accepted.isValid() || ((scan.preview || scan.full) && !full.isValid())) {
        fail(tr("The scanner does not report a usable physical scan area."));
        return;
    }
    scan.planned = scan.preview ? full : expanded(scan.selection, scan.margin);
    const auto target = scan.full ? full : scan.planned;
    QSet<QString> blocked;
    for (auto it = scan.attempts.cbegin(); it != scan.attempts.cend(); ++it)
        if (it.value() >= 2)
            blocked.insert(it.key());
    if (const auto change = nextEdge(scan.current, target, blocked)) {
        if (writeAreaOption(change->option.descriptor, change->target))
            return;
        fail(tr("The scanner could not set the scan area."));
        return;
    }
    if (option(scan.current, "source"_L1).value("value"_L1) != option(scan.original, "source"_L1).value("value"_L1)) {
        fail(tr("The scanner changed the source while setting the scan area."));
        return;
    }
    const auto original = reported(scan.original);
    if (!scan.preview && (original.xDpi != geometry.xDpi || original.yDpi != geometry.yDpi)) {
        fail(tr("The scan area changed the main resolution. Check the settings before scanning."));
        return;
    }
    if (!covers(accepted, scan.preview ? full : scan.selection)) {
        if (!scan.preview && !scan.full && covers(full, scan.selection)) {
            scan.full = true;
            scan.attempts.clear();
            advanceAreaScan();
            return;
        }
        fail(scan.preview ? tr("The scanner did not accept its full flatbed area.")
                          : tr("The scanner cannot cover the selection. Adjust or clear the area to continue."));
        return;
    }
    scan.accepted = accepted;
    scan.geometry = geometry;
    if (scan.full) {
        scan.stage = AreaScan::Stage::Confirming;
        emit coverageConfirmationRequested();
        return;
    }
    acceptCoverage(true);
}

void ScannerSession::acceptCoverage(bool accepted)
{
    if (!m_areaScan)
        return;
    if (!accepted) {
        m_areaScan->notice = tr("Scan cancelled.");
        restoreAreaOptions();
        return;
    }
    m_areaScan->stage = AreaScan::Stage::Capturing;
    startCapture();
    if (!m_capture && m_areaScan) {
        m_areaScan->notice = m_notice;
        restoreAreaOptions();
    }
}

void ScannerSession::restoreAreaOptions()
{
    auto &scan = *m_areaScan;
    if (!scan.writes && scan.stage != AreaScan::Stage::Capturing) {
        finishAreaScan(true);
        return;
    }
    scan.stage = AreaScan::Stage::RestoreRead;
    scan.attempts.clear();
    scan.writes = 0;
    if (m_controller.state() == State::Ready && m_controller.deviceState() == DeviceState::Connected)
        m_request = m_controller.listOptions();
    if (!m_request && m_areaScan) {
        scan.current = {};
        finishAreaScan(false);
    }
}

void ScannerSession::restoreNextOption()
{
    auto &scan = *m_areaScan;
    QHash<QString, QJsonObject> actual;
    for (const auto &entry : scan.current.value("options"_L1).toArray()) {
        const auto current = entry.toObject();
        const auto name = current.value("name"_L1).toString();
        if (actual.contains(name))
            actual.insert(name, {});
        else
            actual.insert(name, current);
    }
    QList<QJsonObject> candidates;
    for (const auto &entry : scan.original.value("options"_L1).toArray()) {
        const auto previous = entry.toObject();
        if (previous.contains("value"_L1) && previous.value("writable"_L1).toBool())
            candidates.append(previous);
    }
    // Restore resolution and other dependencies before the edges. On each
    // axis, reopen an expanding edge before moving the opposite edge inward.
    const auto priority = [&](const QJsonObject &previous) {
        const auto name = previous.value("name"_L1).toString();
        if (name == "preview"_L1 || name == "source"_L1 || name == "resolution-bind"_L1)
            return 0;
        if (name == "resolution"_L1 || name == "x-resolution"_L1 || name == "y-resolution"_L1)
            return 1;
        for (size_t i = 0; i < EdgeNames.size(); ++i) {
            if (name != QLatin1StringView(EdgeNames[i]))
                continue;
            const WordOption current{actual.value(name)};
            const WordOption wanted{previous};
            const bool expanding = i < 2 ? wanted.value() < current.value() : wanted.value() > current.value();
            return expanding ? 3 : 4;
        }
        return 2;
    };
    std::stable_sort(candidates.begin(), candidates.end(), [&](const auto &a, const auto &b) {
        return priority(a) < priority(b);
    });

    bool restored = true;
    for (const auto &previous : std::as_const(candidates)) {
        const auto name = previous.value("name"_L1).toString();
        const auto current = actual.value(name);
        const auto value = previous.value("value"_L1);
        if (sameOption(previous, current) && current.value("value"_L1) == value)
            continue;
        if (actual.contains(name) && current.isEmpty()) {
            const auto index = previous.value("index"_L1).toInt(-1);
            const auto options = scan.current.value("options"_L1).toArray();
            if (index >= 0 && index < options.size()) {
                const auto indexed = options.at(index).toObject();
                if (indexed.value("name"_L1).toString() == name && sameOption(previous, indexed)
                    && indexed.value("value"_L1) == value)
                    continue;
            }
        }
        restored = false;
        if (scan.writes < MaxWrites && scan.attempts.value(name) < 2 && sameOption(previous, current)
            && current.value("writable"_L1).toBool() && writeAreaOption(current, value))
            return;
    }
    const auto before = reported(scan.original);
    const auto after = reported(scan.current);
    finishAreaScan(restored && coordinateContext(scan.original) == coordinateContext(scan.current)
                   && before.xDpi == after.xDpi && before.yDpi == after.yDpi);
}

void ScannerSession::finishAreaScan(bool restored)
{
    auto scan = std::exchange(m_areaScan, std::nullopt);
    if (!scan->current.isEmpty() || !restored)
        setSnapshot(scan->current);
    m_notice = scan->notice;
    if (!restored) {
        if (scan->preview && scan->page)
            m_notice = tr("The previous preview was kept.");
        if (!m_notice.isEmpty())
            m_notice += u' ';
        m_notice += tr("Some scanner settings could not be restored. Check the actual values or reconnect.");
    }
    if (!m_closeRequested && !scan->cancelled && scan->page) {
        if (scan->preview) {
            if (restored)
                emit previewReady(scan->page);
        } else {
            emit pageReady(scan->page);
        }
    }
    if (m_closeRequested)
        stopWhenClosed();
    emit changed();
}

} // namespace NanoScanStudio

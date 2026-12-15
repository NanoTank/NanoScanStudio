// SPDX-License-Identifier: GPL-3.0-or-later
#include "scannersession.h"

#include "scangeometry.h"

#include <QJsonArray>
#include <QRegularExpression>

#include <algorithm>
#include <cmath>
#include <utility>

namespace NanoScanStudio {
namespace {

using namespace Qt::StringLiterals;
using namespace ScanGeometry;
using State = ScannerController::State;
using DeviceState = ScannerController::DeviceState;

QHash<QString, QJsonObject> indexedOptions(const QJsonObject &snapshot)
{
    QHash<QString, QJsonObject> result;
    for (const auto &entry : snapshot.value("options"_L1).toArray()) {
        const auto record = entry.toObject();
        const auto name = record.value("name"_L1).toString();
        if (name.isEmpty())
            continue;
        if (result.contains(name))
            result.insert(name, {});
        else
            result.insert(name, record);
    }
    return result;
}

constexpr int MaxWrites = 96;

bool sameScanMode(const QJsonObject &before, const QJsonObject &after)
{
    return option(before, "mode"_L1).value("value"_L1) == option(after, "mode"_L1).value("value"_L1)
        && option(before, "depth"_L1).value("value"_L1) == option(after, "depth"_L1).value("value"_L1);
}

QJsonObject captureSettings(const QJsonObject &snapshot)
{
    QJsonObject result;
    const auto indexed = indexedOptions(snapshot);
    for (auto it = indexed.cbegin(); it != indexed.cend(); ++it) {
        const auto &record = it.value();
        if (record.value("active"_L1).toBool() && record.contains("value"_L1)
            && (record.value("writable"_L1).toBool() || it.key() == "mode"_L1
                || it.key() == "depth"_L1 || it.key() == "source"_L1))
            result.insert(it.key(), record.value("value"_L1));
    }
    return result;
}

QString preferredPreviewMode(const QJsonObject &mode)
{
    static const QRegularExpression color(u"\\b(colou?r|rgb)\\b"_s, QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression fast(u"\\bfast\\b"_s, QRegularExpression::CaseInsensitiveOption);
    const auto rank = [&](const QString &value) {
        return color.match(value).hasMatch() ? (fast.match(value).hasMatch() ? 2 : 1) : 0;
    };
    auto preferred = mode.value("value"_L1).toString();
    const auto domain = mode.value("constraint"_L1).toObject();
    if (preferred.isEmpty() || !mode.value("writable"_L1).toBool() || domain.value("kind"_L1) != "strings"_L1)
        return preferred;
    for (const auto &value : domain.value("values"_L1).toArray()) {
        const auto candidate = value.toString();
        if (rank(candidate) > rank(preferred))
            preferred = candidate;
    }
    return preferred;
}

bool previewResolutionsAvailable(const QJsonObject &snapshot, const QHash<QString, double> &resolutions)
{
    for (auto it = resolutions.cbegin(); it != resolutions.cend(); ++it) {
        const auto name = it.key().toLatin1();
        const WordOption control{option(snapshot, QLatin1StringView(name))};
        if (!control.valid() || control.unit() != "dpi"_L1)
            return false;
        const auto word = control.writable() ? resolutionWord(control, it.value()) : control.value();
        if (std::abs(word / control.scale() - it.value()) > Epsilon)
            return false;
    }
    return true;
}

} // namespace

void ScannerSession::beginAreaScan(bool preview, QRectF selection, double margin,
                                   const QHash<QString, double> &resolutions, bool fullFlatbed)
{
    m_notice.clear();
    m_areaScan.emplace();
    auto &scan = *m_areaScan;
    scan.preview = preview;
    scan.fullFlatbed = fullFlatbed;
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
    scan.lastWrite = name;
    m_request = m_controller.setOption({sessionId(), scan.current.value("generation"_L1).toInt(),
                                        option.value("index"_L1).toInt()}, Device::Action::Value, value);
    if (m_request && scan.stage == AreaScan::Stage::Preparing)
        scan.requestedOptions.insert(name);
    return m_request.has_value();
}

void ScannerSession::receiveAreaOptions(const Device::Reply &reply)
{
    auto &scan = *m_areaScan;
    using Stage = AreaScan::Stage;
    scan.current = reply.data.contains("options"_L1) ? reply.data : QJsonObject{};
    if (scan.stage != Stage::Reading && !scan.current.isEmpty()) {
        const auto latest = indexedOptions(scan.current);
        for (auto it = scan.originalWritable.cbegin(); it != scan.originalWritable.cend(); ++it) {
            const auto actual = latest.value(it.key());
            if (sameOption(it.value(), actual) && actual.contains("value"_L1)
                && it.value().value("value"_L1) != actual.value("value"_L1))
                scan.changedOptions.insert(it.key());
        }
    }
    if (scan.stage == Stage::RestoreRead || scan.stage == Stage::Restoring) {
        if (scan.stage == Stage::Restoring)
            scan.restoreErrors.insert(scan.lastWrite, reply.error);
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
    if (scan.stage == Stage::CheckingPass) {
        validateMultiPass(reply);
        return;
    }
    if (scan.stage == Stage::Reading) {
        if (scan.current.isEmpty()) {
            scan.notice = tr("The scanner settings could not be read.");
            finishAreaScan(true);
            return;
        }
        scan.original = scan.current;
        const auto indexed = indexedOptions(scan.original);
        for (auto it = indexed.cbegin(); it != indexed.cend(); ++it)
            if (it.value().contains("value"_L1) && it.value().value("writable"_L1).toBool())
                scan.originalWritable.insert(it.key(), it.value());
        scan.stage = Stage::Preparing;
        if (!sameCoordinateContext(m_snapshot, scan.current)
            || (m_multi && (!supportsMultiScan(scan.current) || !sameScanMode(m_snapshot, scan.current)
                            || captureSettings(m_snapshot) != captureSettings(scan.current)))
            || reported(m_snapshot).xDpi != reported(scan.current).xDpi
            || reported(m_snapshot).yDpi != reported(scan.current).yDpi) {
            scan.notice = tr("Scanner geometry or resolution changed. Check the refreshed settings before scanning.");
            finishAreaScan(true);
            return;
        }
        if (const auto &saved = m_areaCorrection;
            !scan.preview && scan.selection.isValid() && saved
            && saved->device == m_connected && saved->selection == scan.selection && saved->margin == scan.margin
            && sameCoordinateContext(saved->options, scan.original) && sameScanMode(saved->options, scan.original)) {
            const auto prior = reported(saved->options);
            const auto current = reported(scan.original);
            if (prior.xDpi == current.xDpi && prior.yDpi == current.yDpi)
                scan.reusedArea = saved->area;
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
    if (m_multi && !scan.selection.isValid() && !scan.fullFlatbed) {
        scan.geometry = reported(scan.current);
        acceptCoverage(true);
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
        const auto mode = option(scan.current, "mode"_L1);
        const auto currentMode = mode.value("value"_L1);
        const auto originalMode = option(scan.original, "mode"_L1).value("value"_L1);
        const auto modeAttempts = scan.attempts.value(u"mode"_s);
        if (modeAttempts == 0) {
            const auto preferred = preferredPreviewMode(mode);
            if (!preferred.isEmpty() && preferred != currentMode.toString()) {
                if (writeAreaOption(mode, preferred))
                    return;
                fail(tr("The scanner could not set the preview mode."));
                return;
            }
        } else if (currentMode != originalMode
                   && (!flatbed(scan.current) || !bounds(scan.current).isValid()
                       || option(scan.current, "source"_L1).value("value"_L1)
                           != option(scan.original, "source"_L1).value("value"_L1)
                       || !previewResolutionsAvailable(scan.current, scan.resolutions))) {
            if (modeAttempts == 1 && writeAreaOption(mode, originalMode))
                return;
            fail(tr("The scanner could not restore the scan mode for the preview."));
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
    const bool wholeSurface = scan.preview || scan.fullFlatbed || scan.full;
    if (!accepted.isValid() || (wholeSurface && !full.isValid())) {
        fail(tr("The scanner does not report a usable physical scan area."));
        return;
    }
    scan.planned = scan.preview || scan.fullFlatbed ? full : expanded(scan.selection, scan.margin);
    if (full.isValid())
        scan.planned = scan.planned.intersected(full);
    if (scan.reusedArea && !scan.retryArea
        && (!covers(full, *scan.reusedArea) || covers(*scan.reusedArea, full))) {
        scan.reusedArea.reset();
        m_areaCorrection.reset();
        scan.attempts.clear();
    }
    const auto target = wholeSurface ? full : scan.retryArea.value_or(scan.reusedArea.value_or(scan.planned));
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
    if ((m_multi || scan.reusedArea || scan.retryArea) && !sameScanMode(scan.original, scan.current)) {
        fail(tr("The scanner changed the mode while setting the scan area."));
        return;
    }
    if (scan.selection.isValid() && !covers(accepted, scan.selection)) {
        if (!scan.retryArea && !scan.full && covers(full, scan.selection)) {
            if (scan.reusedArea) {
                scan.reusedArea.reset();
                m_areaCorrection.reset();
            }
            scan.full = true;
            scan.attempts.clear();
            advanceAreaScan();
            return;
        }
        fail(tr("The scanner cannot cover the selection. Adjust or clear the area to continue."));
        return;
    }
    if (scan.retryArea && accepted == millimeters(scan.geometry)) {
        fail(tr("The delivered raster may cut off the selection. The previous image was kept."));
        return;
    }
    scan.geometry = geometry;
    if (scan.full) {
        scan.stage = AreaScan::Stage::Confirming;
        emit coverageConfirmationRequested();
        return;
    }
    acceptCoverage(true);
}

bool ScannerSession::retryAreaCapture(QRectF coverage)
{
    auto &scan = *m_areaScan;
    const auto full = bounds(scan.current);
    if (!coverage.isValid() || !full.isValid() || scan.full || scan.retryArea || !flatbed(scan.current))
        return false;

    const auto accepted = millimeters(scan.geometry);
    const auto shortX = accepted.right() - coverage.right();
    const auto shortY = accepted.bottom() - coverage.bottom();
    constexpr double MmPerInch = 25.4;
    const auto retry = accepted.adjusted(0, 0,
        shortX > Epsilon ? shortX + MmPerInch / *scan.geometry.xDpi : 0,
        shortY > Epsilon ? shortY + MmPerInch / *scan.geometry.yDpi : 0).intersected(full);
    // Keep the same origin. Allow for the measured loss and one pixel of
    // rounding, then check whether the reachable extension can cover the area.
    if (covers(retry, full) || !covers(retry.adjusted(0, 0, -shortX, -shortY), scan.selection)
        || !nextEdge(scan.current, retry))
        return false;

    m_request = m_controller.listOptions();
    if (!m_request)
        return false;
    scan.retryArea = retry;
    scan.stage = AreaScan::Stage::Preparing;
    scan.attempts.clear();
    scan.writes = 0;
    emit changed();
    return true;
}

void ScannerSession::acceptCoverage(bool accepted)
{
    if (!m_areaScan)
        return;
    if (!accepted || m_areaScan->cancelled) {
        m_areaScan->notice = tr("Scan cancelled.");
        restoreAreaOptions();
        return;
    }
    m_areaScan->stage = AreaScan::Stage::Capturing;
    if (m_multi) {
        if (!supportsMultiScan(m_areaScan->current)) {
            m_areaScan->notice = tr("The scanner left a compatible flatbed mode.");
            restoreAreaOptions();
            return;
        }
        m_multi->settings = captureSettings(m_areaScan->current);
    }
    startCapture();
    if (!m_capture && m_areaScan) {
        m_areaScan->notice = m_notice;
        restoreAreaOptions();
    }
}

void ScannerSession::restoreAreaOptions()
{
    auto &scan = *m_areaScan;
    if (!scan.writes && scan.stage != AreaScan::Stage::Capturing && scan.stage != AreaScan::Stage::CheckingPass) {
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
    const auto actual = indexedOptions(scan.current);
    const auto affected = scan.requestedOptions | scan.changedOptions;
    QList<QJsonObject> candidates;
    for (const auto &name : affected) {
        const auto previous = scan.originalWritable.value(name);
        if (!previous.isEmpty())
            candidates.append(previous);
    }
    // Restore resolution and other dependencies before the edges. On each
    // axis, reopen an expanding edge before moving the opposite edge inward.
    const auto priority = [&](const QJsonObject &previous) {
        const auto name = previous.value("name"_L1).toString();
        if (name == "preview"_L1 || name == "source"_L1)
            return 0;
        if (name == "mode"_L1)
            return 1;
        if (name == "resolution-bind"_L1)
            return 2;
        if (name == "depth"_L1 || name == "resolution"_L1 || name == "x-resolution"_L1 || name == "y-resolution"_L1)
            return 3;
        for (size_t i = 0; i < EdgeNames.size(); ++i) {
            if (name != QLatin1StringView(EdgeNames[i]))
                continue;
            const WordOption current{actual.value(name)};
            const WordOption wanted{previous};
            const bool expanding = i < 2 ? wanted.value() < current.value() : wanted.value() > current.value();
            return expanding ? 5 : 6;
        }
        return 4;
    };
    std::ranges::sort(candidates, [&](const auto &a, const auto &b) {
        return std::pair{priority(a), a.value("index"_L1).toInt()}
             < std::pair{priority(b), b.value("index"_L1).toInt()};
    });

    scan.restoreIssues.clear();
    for (const auto &previous : std::as_const(candidates)) {
        const auto name = previous.value("name"_L1).toString();
        const auto current = actual.value(name);
        if (equivalentValue(previous, current))
            continue;

        QString reason;
        if (!sameOption(previous, current) || !current.contains("value"_L1) || !current.value("writable"_L1).toBool()) {
            reason = tr("unavailable");
        } else {
            if (scan.writes < MaxWrites && scan.attempts.value(name) < 2
                && writeAreaOption(current, previous.value("value"_L1)))
                return;
            const auto error = scan.restoreErrors.value(name, Device::Error::None);
            reason = error == Device::Error::None ? tr("read-back differs") : deviceError(error);
        }
        scan.restoreIssues.append(tr("%1 (%2)").arg(name, reason));
    }
    const auto before = reported(scan.original);
    const auto after = reported(scan.current);
    const bool geometryRestored = sameCoordinateContext(scan.original, scan.current)
        && before.xDpi == after.xDpi && before.yDpi == after.yDpi;
    if (!geometryRestored && scan.restoreIssues.isEmpty())
        scan.restoreIssues.append(tr("scan geometry or resolution changed"));
    finishAreaScan(scan.restoreIssues.isEmpty());
}

void ScannerSession::finishAreaScan(bool restored)
{
    auto scan = std::exchange(m_areaScan, std::nullopt);
    const auto correctedPage = m_multi && !m_multi->pages.empty() ? m_multi->pages.front() : scan->page;
    if (!restored) {
        m_areaOptionsUncertain = true;
        m_areaCorrection.reset();
    } else if (scan->preview && scan->page) {
        m_areaOptionsUncertain = false;
    } else if (!m_closeRequested && !scan->cancelled && correctedPage && scan->retryArea && !scan->reusedArea
               && !m_connected.isEmpty() && scan->geometry == correctedPage->image().geometry
               && sameScanMode(scan->original, scan->current)) {
        m_areaCorrection = AreaCorrection{m_connected, scan->current, scan->selection, scan->margin,
                                         millimeters(scan->geometry)};
    }
    if (!scan->current.isEmpty() || !restored)
        setSnapshot(scan->current);
    m_notice = scan->notice;
    if (!restored) {
        if (!m_notice.isEmpty())
            m_notice += u' ';
        m_notice += tr("Some scanner settings could not be restored. Check the actual values or reconnect.");
        if (!scan->restoreIssues.isEmpty())
            m_notice += u' ' + scan->restoreIssues.join(u" · "_s);
    }
    if (m_multi) {
        finishMultiCapture(restored);
        return;
    }
    if (!m_closeRequested && !scan->cancelled && scan->page) {
        if (scan->preview)
            emit previewReady(scan->page, restored);
        else
            emit pageReady(scan->page);
    }
    if (m_closeRequested)
        stopWhenClosed();
    emit changed();
}

void ScannerSession::validateMultiPass(const Device::Reply &reply)
{
    auto &scan = *m_areaScan;
    auto &multi = *m_multi;
    if (!reply.connected || reply.error != Device::Error::None || !supportsMultiScan(scan.current)
        || captureSettings(scan.current) != multi.settings || reported(scan.current) != scan.geometry) {
        scan.notice = tr("The scanner settings could not be confirmed for all passes.");
    } else {
        multi.completedMilliseconds += multi.passClock.elapsed();
        multi.pages.push_back(std::move(scan.page));
        if (!scan.cancelled && int(multi.pages.size()) < multi.requested) {
            scan.stage = AreaScan::Stage::Capturing;
            startCapture();
            if (m_capture)
                return;
            scan.notice = m_notice;
        }
    }
    if (scan.cancelled)
        scan.notice = tr("Multi-scan cancelled.");
    restoreAreaOptions();
}

} // namespace NanoScanStudio

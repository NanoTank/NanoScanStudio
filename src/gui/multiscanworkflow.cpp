// SPDX-License-Identifier: GPL-3.0-or-later
#include "scannersession.h"

#include "scangeometry.h"

#include <QFutureWatcher>
#include <QRegularExpression>

#include <algorithm>

namespace NanoScanStudio {
namespace {

using namespace Qt::StringLiterals;

constexpr int CaptureUnits = 1000;
constexpr int RegistrationEnd = 350;

QString remaining(qint64 milliseconds, bool acquisition = false)
{
    if (milliseconds < 1000 || milliseconds > 3600000)
        return {};
    const int seconds = (milliseconds + 999) / 1000;
    return acquisition ? ScannerSession::tr("About %n second(s) of scanning remaining.", nullptr, seconds)
                       : ScannerSession::tr("About %n second(s) remaining.", nullptr, seconds);
}

} // namespace

bool ScannerSession::supportsMultiScan(const QJsonObject &snapshot)
{
    const auto source = ScanGeometry::option(snapshot, "source"_L1).value("value"_L1).toString();
    if (snapshot.isEmpty() || !ScanGeometry::flatbed(snapshot)
        || (source.isEmpty() && !ScanGeometry::bounds(snapshot).isValid())
        || source.contains("adf"_L1, Qt::CaseInsensitive) || source.contains("feeder"_L1, Qt::CaseInsensitive))
        return false;
    const auto mode = ScanGeometry::option(snapshot, "mode"_L1).value("value"_L1).toString();
    const auto depth = ScanGeometry::option(snapshot, "depth"_L1).value("value"_L1);
    const auto halftoning = ScanGeometry::option(snapshot, "halftoning"_L1).value("value"_L1);
    static const QRegularExpression tonal(u"\\b(colou?r|rgb|gr[ae]y(?:scale)?)\\b"_s,
                                          QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression binary(u"line[ -]?art|black|mono|halftone|diffusion|dither|\\b1[ -]?bit\\b"_s,
                                           QRegularExpression::CaseInsensitiveOption);
    return tonal.match(mode).hasMatch() && !binary.match(mode).hasMatch()
        && !halftoning.toBool() && !binary.match(halftoning.toString()).hasMatch()
        && !ScanGeometry::option(snapshot, "hand-scanner"_L1).value("value"_L1).toBool()
        && (!depth.isDouble() || depth == 8 || depth == 16);
}

bool ScannerSession::multiScanAvailable() const
{
    return supportsMultiScan(m_snapshot);
}

bool ScannerSession::setScanPasses(int passes)
{
    const int accepted = (passes == 3 || passes == 5) && multiScanAvailable() ? passes : 1;
    if (m_scanPasses != accepted && !isCapturing()) {
        m_scanPasses = accepted;
        emit changed();
    }
    return m_scanPasses == passes;
}

void ScannerSession::startMultiCapture()
{
    m_multi.emplace();
    m_multi->requested = m_scanPasses;
    m_multi->pages.reserve(m_scanPasses);
}

bool ScannerSession::checkMultiPage(const Capture::Page &page) const
{
    const auto &image = page.image();
    const auto &frame = image.frames.front();
    if (frame.depth != 8 && frame.depth != 16)
        return false;
    if (m_multi->pages.empty())
        return true;
    const auto &reference = *m_multi->pages.front();
    const auto &first = reference.image().frames.front();
    return frame.width == first.width && frame.height() == first.height() && frame.depth == first.depth
        && (frame.format == Capture::Format::Gray) == (first.format == Capture::Format::Gray)
        && image.geometry == reference.image().geometry && image.startedGeometry == reference.image().startedGeometry
        && page.iccProfile() == reference.iccProfile();
}

void ScannerSession::finishMultiCapture(bool restored)
{
    if (m_closeRequested) {
        clearMultiCapture();
    } else if (restored && !m_multi->cancelled && int(m_multi->pages.size()) == m_multi->requested) {
        startMerge();
    } else {
        offerMultiRecovery(m_notice.isEmpty() ? tr("The multi-scan could not be completed.") : m_notice, true);
    }
}

void ScannerSession::startMerge()
{
    auto &multi = *m_multi;
    std::vector<Capture::PageRef> inputs = multi.pages;
    // With four available pages, try each three-page subset only as needed.
    if (inputs.size() == 4)
        inputs.erase(inputs.begin() + (3 - multi.subset));
    const auto task = MultiScan::start(std::move(inputs), m_controller.captureStore());
    multi.merge = task.status;
    multi.mergeClock.invalidate();
    multi.measuredMergeProgress = 0;
    auto *watcher = new QFutureWatcher<MultiScan::Result>(this);
    connect(watcher, &QFutureWatcher<MultiScan::Result>::finished, this, [this, watcher] {
        watcher->deleteLater();
        finishMerge(watcher->result());
    });
    watcher->setFuture(task.result);
    m_mergeTimer.start();
    emit changed();
}

void ScannerSession::updateMergeProgress()
{
    if (!m_multi || !m_multi->merge)
        return;
    auto &multi = *m_multi;
    const int progress = multi.merge->progress.load(std::memory_order_relaxed);
    if (!multi.mergeClock.isValid() && progress >= RegistrationEnd && progress < 1000) {
        multi.mergeClock.start();
        multi.measuredMergeProgress = progress;
    }
    emit changed();
}

void ScannerSession::finishMerge(const MultiScan::Result &result)
{
    m_mergeTimer.stop();
    auto &multi = *m_multi;
    multi.merge.reset();
    if (m_closeRequested) {
        clearMultiCapture();
        return;
    }
    if (multi.cancelled || result.error == MultiScan::Error::Cancelled) {
        offerMultiRecovery(tr("Multi-scan cancelled."), true);
        return;
    }
    if (result.error == MultiScan::Error::UnreliableAlignment && multi.pages.size() == 4 && multi.subset < 3) {
        ++multi.subset;
        startMerge();
        return;
    }
    if (!result.page) {
        offerMultiRecovery(result.error == MultiScan::Error::UnreliableAlignment
            ? tr("The scans could not be aligned reliably.")
            : tr("The scans could not be merged."), false);
        return;
    }
    const int used = std::ranges::count_if(result.samples, [](const auto &sample) {
        return sample.alignment == MultiScan::Alignment::Reference || sample.alignment == MultiScan::Alignment::Registered;
    });
    const auto page = result.page->withMultiSampling({multi.pages.front()->image().frames.front().depth, multi.requested, used});
    if (!page) {
        offerMultiRecovery(tr("The merged result could not be prepared."), false);
        return;
    }
    m_notice = tr("Multi-scan complete — %1 of %2 scans used.").arg(used).arg(multi.requested);
    clearMultiCapture();
    emit pageReady(page);
}

void ScannerSession::offerMultiRecovery(const QString &reason, bool allowMerge)
{
    m_notice = reason;
    if (m_multi->pages.empty()) {
        clearMultiCapture();
        return;
    }
    const int available = int(m_multi->pages.size());
    const int mergeCount = allowMerge && available >= 3 ? (available == 5 ? 5 : 3) : 0;
    m_multi->awaitingDecision = true;
    m_multi->recoveryCount = mergeCount;
    emit changed();
    emit multiScanRecoveryRequested(reason, available, mergeCount);
}

void ScannerSession::resolveMultiScan(Recovery action)
{
    if (!m_multi || !m_multi->awaitingDecision || m_closeRequested)
        return;
    if (action == Recovery::Merge && m_multi->recoveryCount > 0) {
        m_multi->awaitingDecision = false;
        m_multi->cancelled = false;
        m_multi->subset = 0;
        startMerge();
    } else if (action == Recovery::UseSingle) {
        const auto page = m_multi->pages.front();
        m_notice = tr("Single scan accepted.");
        clearMultiCapture();
        emit pageReady(page);
    } else {
        clearMultiCapture();
    }
}

void ScannerSession::clearMultiCapture()
{
    m_multi.reset();
    if (m_closeRequested)
        stopWhenClosed();
    else
        emit changed();
}

std::optional<Capture::Progress> ScannerSession::progress() const
{
    if (!m_multi)
        return m_controller.captureState() == ScannerController::CaptureState::Acquiring ? m_progress : std::nullopt;

    const auto &multi = *m_multi;
    const qint64 completed = multi.pages.size() * CaptureUnits;
    if (multi.merge) {
        const int steps = multi.pages.size() == 4 ? 4 : 1;
        const int progress = multi.merge->progress.load(std::memory_order_relaxed);
        return Capture::Progress{completed + (multi.subset * 1000 + progress) / steps, completed + 1000};
    }
    qint64 current = 0;
    if (m_progress && m_progress->total)
        current = m_progress->bytes * CaptureUnits / *m_progress->total;
    else if (m_areaScan && m_areaScan->stage == AreaScan::Stage::CheckingPass)
        current = CaptureUnits;
    return Capture::Progress{completed + current, (multi.requested + 1) * CaptureUnits};
}

QString ScannerSession::multiScanStatus() const
{
    const auto &multi = *m_multi;
    if (multi.cancelled || m_closeRequested)
        return tr("Cancelling multi-scan…");
    if (multi.merge) {
        const int progress = multi.merge->progress.load(std::memory_order_relaxed);
        auto status = progress < RegistrationEnd ? tr("Aligning the scans…") : tr("Merging the multi-scan…");
        const int measured = progress - multi.measuredMergeProgress;
        if (multi.mergeClock.isValid() && measured >= 100 && multi.mergeClock.elapsed() >= 400) {
            const auto time = remaining(multi.mergeClock.elapsed() * (1000 - progress) / measured);
            if (!time.isEmpty())
                status += u' ' + time;
        }
        return status;
    }
    const int completed = int(multi.pages.size());
    if (m_areaScan && (m_areaScan->stage == AreaScan::Stage::RestoreRead || m_areaScan->stage == AreaScan::Stage::Restoring))
        return tr("Restoring scanner settings…");
    auto status = tr("Scan %1 of %2…").arg(std::min(completed + 1, multi.requested)).arg(multi.requested);
    if (m_areaScan && m_areaScan->retryArea && completed == 0)
        status += u' ' + tr("Correcting the scan area and scanning again…");
    if (completed > 0 && completed < multi.requested) {
        const auto average = multi.completedMilliseconds / completed;
        const auto elapsed = multi.passClock.isValid() ? std::min(average, multi.passClock.elapsed()) : 0;
        const auto time = remaining(average * (multi.requested - completed) - elapsed, true);
        if (!time.isEmpty())
            status += u' ' + time;
    }
    return status;
}

} // namespace NanoScanStudio

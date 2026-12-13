// SPDX-License-Identifier: GPL-3.0-or-later
#include "sanesession.h"
#include "sanecancellation.h"

#include <QScopeGuard>
#include <QThread>

#include <limits>
#include <string_view>

#include <sane/saneopts.h>

namespace NanoScanStudio {
namespace {

using namespace Capture;

using Acquisition = std::variant<Problem, Image>;

Problem backendProblem(Stage stage, SANE_Status status)
{
    if (status < SANE_STATUS_UNSUPPORTED || status > SANE_STATUS_ACCESS_DENIED)
        return {Error::InvalidData, stage, {}};
    return {Error::Backend, stage, static_cast<int>(status)};
}

std::optional<Format> formatOf(SANE_Frame frame)
{
    switch (frame) {
    case SANE_FRAME_GRAY: return Format::Gray;
    case SANE_FRAME_RGB: return Format::Rgb;
    case SANE_FRAME_RED: return Format::Red;
    case SANE_FRAME_GREEN: return Format::Green;
    case SANE_FRAME_BLUE: return Format::Blue;
    default: return std::nullopt;
    }
}

Acquisition acquire(SANE_Handle handle, Writer &writer, Image image, SaneCancellation &cancellation,
                    const std::function<Geometry()> &readGeometry, const std::function<void(Progress)> &progress)
{
    // SANE requires cancellation after the final EOF as well as on failure.
    const auto cancel = qScopeGuard([handle] { sane_cancel(handle); });
    std::array<SANE_Byte, BlockBytes> buffer;
    do {
        const auto start = cancellation.call(handle, [handle] { return sane_start(handle); });
        if (start != SANE_STATUS_GOOD)
            return backendProblem(Stage::Start, start);
        if (cancellation.requested())
            return Problem{Error::Cancelled, Stage::Start, {}};
        SANE_Parameters params{};
        if (const auto status = sane_get_parameters(handle, &params); status != SANE_STATUS_GOOD)
            return backendProblem(Stage::Parameters, status);
        if (image.frames.empty())
            image.startedGeometry = readGeometry();
        const auto format = formatOf(params.format);
        if (!format || (params.last_frame != SANE_FALSE && params.last_frame != SANE_TRUE))
            return Problem{Error::InvalidData, Stage::Parameters, {}};

        Frame frame{*format, params.pixels_per_line, params.depth, params.bytes_per_line,
                    params.lines, params.last_frame == SANE_TRUE};
        if (auto problem = checkFrame(image, frame); problem.error != Error::None)
            return problem;
        image.byteOrder = byteOrder(frame.depth);

        const qint64 height = frame.declaredHeight != -1 ? frame.declaredHeight
            : image.frames.empty() ? -1 : image.frames.front().height();
        const qint64 frameLimit = qint64(frame.stride) * (height == -1 ? std::numeric_limits<int>::max() : height);
        if (height != -1) {
            const qint64 planesLeft = frame.last ? 0 : 2 - qint64(image.frames.size());
            const qint64 planeMinimum = height * frame.sampleBytesPerRow();
            if (planesLeft && planeMinimum > (MaxImageBytes - image.bytes - frameLimit) / planesLeft)
                return Problem{Error::ResourceLimit, Stage::Parameters, {}};
            if (auto problem = writer.checkSpace(frameLimit + planesLeft * planeMinimum, Stage::Write);
                problem.error != Error::None)
                return problem;
        }
        const std::optional<qint64> total = frame.last && image.frames.empty() && height != -1
            ? std::optional(frameLimit) : std::nullopt;
        while (true) {
            SANE_Int length = 0;
            const auto status = cancellation.call(handle, [&] {
                return sane_read(handle, buffer.data(), int(buffer.size()), &length);
            });
            if (length < 0 || length > int(buffer.size()) || (status != SANE_STATUS_GOOD && length != 0))
                return Problem{Error::InvalidData, Stage::Read, {}};
            if (status == SANE_STATUS_EOF)
                break;
            if (status != SANE_STATUS_GOOD)
                return backendProblem(Stage::Read, status);
            if (cancellation.requested())
                return Problem{Error::Cancelled, Stage::Read, {}};
            if (length == 0) {
                QThread::msleep(10);
                continue;
            }
            if (length > frameLimit - frame.bytes)
                return Problem{height == -1 ? Error::ResourceLimit : Error::InvalidData, Stage::Read, {}};
            if (length > MaxImageBytes - image.bytes - frame.bytes)
                return Problem{Error::ResourceLimit, Stage::Write, {}};
            if (auto problem = writer.append(QByteArrayView(reinterpret_cast<const char *>(buffer.data()), length));
                problem.error != Error::None)
                return problem;
            frame.bytes += length;
            progress({image.bytes + frame.bytes, total});
        }
        if (!completeFrame(frame) || (!image.frames.empty() && frame.height() != image.frames.front().height()))
            return Problem{Error::InvalidData, Stage::Read, {}};
        image.bytes += frame.bytes;
        image.frames.push_back(frame);
    } while (!image.frames.back().last);
    return image;
}

} // namespace

Capture::Geometry SaneSession::captureGeometry() const
{
    using namespace Capture;
    constexpr std::array<std::string_view, 7> names{
        SANE_NAME_SCAN_RESOLUTION, SANE_NAME_SCAN_X_RESOLUTION, SANE_NAME_SCAN_Y_RESOLUTION,
        SANE_NAME_SCAN_TL_X, SANE_NAME_SCAN_TL_Y, SANE_NAME_SCAN_BR_X, SANE_NAME_SCAN_BR_Y};
    std::array<std::optional<double>, 3> resolutions{};
    Geometry result;
    if (!m_snapshotValid)
        return result;
    std::array<bool, names.size()> seen{};
    for (int i = 1; i < m_count; ++i) {
        const auto *descriptor = sane_get_option_descriptor(m_handle, i);
        if (!descriptor || !descriptor->name || descriptor->size != sizeof(SANE_Word)
            || (descriptor->type != SANE_TYPE_INT && descriptor->type != SANE_TYPE_FIXED)
            || !SANE_OPTION_IS_ACTIVE(descriptor->cap) || !(descriptor->cap & SANE_CAP_SOFT_DETECT))
            continue;

        for (size_t j = 0; j < names.size(); ++j) {
            if (names[j] != descriptor->name)
                continue;
            const auto unit = descriptor->unit;
            const bool fixed = descriptor->type == SANE_TYPE_FIXED;
            auto *resolution = j < resolutions.size() ? &resolutions[j] : nullptr;
            if (seen[j]) {
                if (resolution)
                    resolution->reset();
                else
                    result.edges[j - resolutions.size()].reset();
                break;
            }
            seen[j] = true;
            if (resolution ? unit != SANE_UNIT_DPI : (unit != SANE_UNIT_MM && unit != SANE_UNIT_PIXEL))
                break;
            SANE_Word word = 0;
            if (sane_control_option(m_handle, i, SANE_ACTION_GET_VALUE, &word, nullptr) == SANE_STATUS_GOOD) {
                const double value = fixed ? SANE_UNFIX(word) : word;
                if (!resolution)
                    result.edges[j - resolutions.size()] = Coordinate{
                        unit == SANE_UNIT_PIXEL ? Unit::Pixels : Unit::Millimeters, value};
                else if (value > 0)
                    *resolution = value;
            }
            break;
        }
    }
    result.xDpi = resolutions[1] ? resolutions[1] : resolutions[0];
    result.yDpi = resolutions[2] ? resolutions[2] : resolutions[0];
    return result;
}

std::variant<Capture::Problem, Capture::Image> SaneSession::capture(
    const Capture::Target &target, SaneCancellation &cancellation,
    const std::function<void(Capture::Progress)> &progress)
{
    using namespace Capture;
    if (cancellation.requested())
        return Problem{Error::Cancelled, Stage::Prepare, {}};
    if (!m_handle)
        return Problem{Error::NoDevice, Stage::Prepare, {}};
    Problem problem;
    const auto writer = Writer::open(target, problem);
    if (!writer)
        return problem;
    if (problem = writer->checkSpace(1, Stage::Write); problem.error != Error::None)
        return problem;
    if (cancellation.requested())
        return Problem{Error::Cancelled, Stage::Prepare, {}};
    Image image{ByteOrder::Unspecified, captureGeometry(), {}};
    SANE_Parameters estimate{};
    const auto status = cancellation.call(m_handle, [&] { return sane_get_parameters(m_handle, &estimate); });
    if (cancellation.requested())
        return Problem{Error::Cancelled, Stage::Prepare, {}};
    if (status == SANE_STATUS_GOOD && estimate.pixels_per_line > 0 && (estimate.lines > 0 || estimate.lines == -1))
        image.estimate = RasterEstimate{estimate.pixels_per_line, estimate.lines};
    auto result = acquire(m_handle, *writer, std::move(image), cancellation, [this] { return captureGeometry(); }, progress);
    if (const auto *image = std::get_if<Image>(&result)) {
        if (cancellation.requested())
            return Problem{Error::Cancelled, Stage::Finalize, {}};
        if (problem = writer->finish(image->bytes); problem.error != Error::None)
            return problem;
    }
    return result;
}

} // namespace NanoScanStudio

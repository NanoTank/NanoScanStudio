// SPDX-License-Identifier: GPL-3.0-or-later
#include "geometry.h"

#include <sane/sane.h>

#include <cstdlib>
#include <iomanip>
#include <iostream>
#include <string_view>
#include <utility>

namespace NanoScanStudio {
namespace {

constexpr std::array GeometryNames{"tl-x", "tl-y", "br-x", "br-y"};
constexpr Box Interior{10.60L, 12.90L, 30.10L, 34.42L};

struct Session {
    SANE_Handle handle = nullptr;

    Session() { require(sane_init(nullptr, nullptr) == SANE_STATUS_GOOD, "sane_init failed"); }
    ~Session()
    {
        if (handle) {
            sane_close(handle);
        }
        sane_exit();
    }

    void open(const char* name)
    {
        const auto status = sane_open(name, &handle);
        if (status != SANE_STATUS_GOOD) {
            std::cerr << "open_status=" << status << '\n';
        }
        require(status == SANE_STATUS_GOOD, "sane_open failed");
    }
};

struct Option {
    SANE_Int index;
    const SANE_Option_Descriptor& descriptor;

    bool active() const { return SANE_OPTION_IS_ACTIVE(descriptor.cap); }
    bool readable() const { return active() && (descriptor.cap & SANE_CAP_SOFT_DETECT); }
    bool writable() const { return active() && SANE_OPTION_IS_SETTABLE(descriptor.cap); }
    bool scalar() const
    {
        return descriptor.size == static_cast<SANE_Int>(sizeof(SANE_Word))
            && (descriptor.type == SANE_TYPE_INT || descriptor.type == SANE_TYPE_FIXED);
    }
    Length wordsPerUnit() const { return descriptor.type == SANE_TYPE_FIXED ? 65536 : 1; }
};

std::optional<Option> find(SANE_Handle device, std::string_view name)
{
    SANE_Word count = 0;
    require(sane_control_option(device, 0, SANE_ACTION_GET_VALUE, &count, nullptr) == SANE_STATUS_GOOD
                && count > 0 && count <= 4096, "invalid option count");
    for (SANE_Int index = 1; index < count; ++index) {
        const auto* descriptor = sane_get_option_descriptor(device, index);
        if (descriptor && descriptor->name && name == descriptor->name) {
            return Option{index, *descriptor};
        }
    }
    return std::nullopt;
}

std::optional<Raw> readWord(SANE_Handle device, const Option& option)
{
    SANE_Word value = 0;
    if (!option.scalar() || !option.readable()
        || sane_control_option(device, option.index, SANE_ACTION_GET_VALUE, &value, nullptr) != SANE_STATUS_GOOD) {
        return std::nullopt;
    }
    return static_cast<Raw>(value);
}

std::optional<Length> dpi(SANE_Handle device, const char* name)
{
    const auto option = find(device, name);
    if (!option || option->descriptor.unit != SANE_UNIT_DPI) {
        return std::nullopt;
    }
    const auto scale = option->wordsPerUnit();
    const auto raw = readWord(device, *option);
    return raw && *raw > 0 ? std::optional<Length>(*raw / scale) : std::nullopt;
}

std::optional<EdgeDomain> domain(const Option& option, std::optional<Length> axisDpi)
{
    if (!option.scalar() || !option.readable() || !option.writable()) {
        return std::nullopt;
    }
    auto scale = option.wordsPerUnit();
    const auto& d = option.descriptor;
    if (d.unit == SANE_UNIT_PIXEL && axisDpi && *axisDpi > 0) {
        scale *= *axisDpi / MillimetersPerInch;
    } else if (d.unit != SANE_UNIT_MM) {
        return std::nullopt;
    }
    if (d.constraint_type == SANE_CONSTRAINT_RANGE && d.constraint.range) {
        const auto range = *d.constraint.range;
        return EdgeDomain{scale, Grid{range.min, range.max, range.quant}};
    }
    if (d.constraint_type == SANE_CONSTRAINT_WORD_LIST && d.constraint.word_list) {
        const auto* words = d.constraint.word_list;
        if (words[0] > 0 && words[0] <= 4096) {
            std::vector<Raw> values(words + 1, words + 1 + words[0]);
            std::ranges::sort(values);
            return EdgeDomain{scale, std::move(values)};
        }
    }
    return std::nullopt;
}

Domains geometryDomains(SANE_Handle device)
{
    const auto sharedDpi = dpi(device, "resolution");
    const auto axisDpi = [&](const char* name) {
        const auto axis = dpi(device, name);
        return axis ? axis : sharedDpi;
    };
    const auto xDpi = axisDpi("x-resolution");
    const auto yDpi = axisDpi("y-resolution");
    Domains result{};
    for (std::size_t edge = 0; edge < result.size(); ++edge) {
        const auto option = find(device, GeometryNames[edge]);
        if (option) {
            result[edge] = domain(*option, (edge == Left || edge == Right) ? xDpi : yDpi);
        }
    }
    return result;
}

Words readGeometry(SANE_Handle device)
{
    Words result{};
    for (std::size_t edge = 0; edge < result.size(); ++edge) {
        const auto option = find(device, GeometryNames[edge]);
        const auto value = option ? readWord(device, *option) : std::nullopt;
        require(value.has_value(), "cannot read accepted coordinate");
        result[edge] = *value;
    }
    return result;
}

struct SetResult {
    Raw returned;
    SANE_Int flags;
};

SetResult setEdge(SANE_Handle device, Edge edge, Raw requested)
{
    const auto option = find(device, GeometryNames[edge]);
    require(option && option->scalar() && option->writable(), "coordinate is not writable");
    SANE_Word value = requested;
    SANE_Int flags = 0;
    require(sane_control_option(device, option->index, SANE_ACTION_SET_VALUE, &value, &flags) == SANE_STATUS_GOOD,
            "setting coordinate failed");
    return {static_cast<Raw>(value), flags};
}

const char* unitName(SANE_Unit unit)
{
    switch (unit) {
    case SANE_UNIT_MM: return "mm";
    case SANE_UNIT_PIXEL: return "pixel";
    case SANE_UNIT_DPI: return "dpi";
    default: return "other";
    }
}

void inspect(SANE_Handle device)
{
    for (const char* name : {"tl-x", "tl-y", "br-x", "br-y", "resolution", "x-resolution", "y-resolution"}) {
        const auto option = find(device, name);
        std::cout << name;
        if (!option) {
            std::cout << " absent\n";
            continue;
        }
        const auto& d = option->descriptor;
        const auto scale = option->wordsPerUnit();
        std::cout << " unit=" << unitName(d.unit) << " type=" << d.type
                  << " active=" << option->active() << " readable=" << option->readable()
                  << " writable=" << option->writable() << " constraint=" << d.constraint_type;
        if (option->scalar() && d.constraint_type == SANE_CONSTRAINT_RANGE && d.constraint.range) {
            const auto range = *d.constraint.range;
            std::cout << " min=" << range.min / scale << " max=" << range.max / scale
                      << " step=" << range.quant / scale;
        } else if (option->scalar() && d.constraint_type == SANE_CONSTRAINT_WORD_LIST && d.constraint.word_list) {
            const auto* words = d.constraint.word_list;
            if (words[0] > 0 && words[0] <= 4096) {
                const auto [low, high] = std::minmax_element(words + 1, words + 1 + words[0]);
                std::cout << " entries=" << words[0] << " min=" << *low / scale << " max=" << *high / scale;
            }
        }
        if (const auto raw = readWord(device, *option)) {
            std::cout << " current=" << *raw / scale;
        }
        std::cout << '\n';
    }
}

void testTransforms()
{
    const EdgeDomain x{200 / MillimetersPerInch, Grid{10, 500, 0}};
    const EdgeDomain y{100 / MillimetersPerInch, std::vector<Raw>{5, 15, 45, 75, 105, 145}};
    const Domains pixelDomains{x, y, x, y};
    const auto requested = plan(Interior, DefaultMargin, pixelDomains);
    require(requested == Words{75, 45, 245, 145}, "per-axis pixel conversion or word-list rounding failed");
    const auto accepted = physical(*requested, pixelDomains);
    require(coverage(Interior, DefaultMargin, accepted) == Coverage::Full, "pixel bounds shrink selection");
    const EdgeDomain grid{1, Grid{5, 24, 4}};
    require(grid.round(14, false) == 13 && grid.round(17.2L, true) == 21 && grid.round(24, true) == 21,
            "range rounding ignored the origin or last grid point");

    auto projected = Interior;
    for (int repeat = 0; repeat < 100; ++repeat) {
        for (std::size_t edge = 0; edge < projected.size(); ++edge) {
            const bool horizontal = edge == Left || edge == Right;
            const auto first = accepted[horizontal ? Left : Top];
            const auto last = accepted[horizontal ? Right : Bottom];
            const Length previewDpi = repeat % 2 == 0 ? 75 : (horizontal ? 150 : 100);
            const Length pixels = std::round((last - first) * previewDpi / MillimetersPerInch);
            const AxisView view{first, last, pixels, repeat % 2 == 0 ? 0.6L : 2.3L,
                                horizontal ? 17.0L : -41.0L};
            projected[edge] = view.toPhysical(view.toView(projected[edge]));
            require(std::abs(projected[edge] - Interior[edge]) < 0.000000001L, "preview coordinate drift");
        }
        require(plan(projected, DefaultMargin, pixelDomains) == requested, "device coordinates changed with view");
    }

    auto missingEdge = pixelDomains;
    missingEdge[Right].reset();
    require(!plan(Interior, DefaultMargin, missingEdge), "missing edge should disable physical selection");
    std::cout << "math=passed anisotropic_pixels=" << (*requested)[Left] << ',' << (*requested)[Top]
              << ',' << (*requested)[Right] << ',' << (*requested)[Bottom]
              << " round_trips=100 missing_edge=unavailable\n";
}

void capture(SANE_Handle device, Box accepted)
{
    const auto resolution = dpi(device, "resolution");
    require(resolution && *resolution == 75, "expected virtual fixture at 75 dpi");
    SANE_Parameters estimate{};
    require(sane_get_parameters(device, &estimate) == SANE_STATUS_GOOD, "cannot estimate scan dimensions");
    require(sane_start(device) == SANE_STATUS_GOOD, "virtual scan startup failed");
    SANE_Parameters frame{};
    require(sane_get_parameters(device, &frame) == SANE_STATUS_GOOD, "cannot get virtual frame parameters");
    const auto expectedWidth = (accepted[Right] - accepted[Left]) * *resolution / MillimetersPerInch;
    const auto expectedHeight = (accepted[Bottom] - accepted[Top]) * *resolution / MillimetersPerInch;
    require(frame.format == SANE_FRAME_GRAY && frame.last_frame && frame.depth == 8
                && frame.pixels_per_line > 0 && frame.lines > 0 && frame.bytes_per_line >= frame.pixels_per_line
                && std::abs(frame.pixels_per_line - expectedWidth) <= 1
                && std::abs(frame.lines - expectedHeight) <= 1, "unexpected virtual raster dimensions");
    const auto expectedBytes = std::int64_t(frame.bytes_per_line) * frame.lines;
    std::array<SANE_Byte, 4096> buffer{};
    std::int64_t received = 0;
    SANE_Status status;
    do {
        SANE_Int size = 0;
        status = sane_read(device, buffer.data(), buffer.size(), &size);
        require(size >= 0 && std::size_t(size) <= buffer.size(), "invalid virtual read count");
        received += size;
        require(received <= expectedBytes, "excess virtual frame data");
    } while (status == SANE_STATUS_GOOD);
    sane_cancel(device);
    require(status == SANE_STATUS_EOF && received == expectedBytes, "incomplete virtual frame");
    std::cout << "calculated_px=" << expectedWidth << 'x' << expectedHeight
              << " estimated_px=" << estimate.pixels_per_line << 'x' << estimate.lines
              << " delivered_px=" << frame.pixels_per_line << 'x' << frame.lines
              << " bytes=" << received << '\n';
}

void testVirtual(SANE_Handle device)
{
    const auto domains = geometryDomains(device);
    const auto requested = plan(Interior, DefaultMargin, domains);
    require(requested.has_value(), "virtual geometry unavailable");
    const auto bounds = physical(*requested, domains);
    require(bounds == Box{9.5L, 11.75L, 31.25L, 35.5L}
                && coverage(Interior, DefaultMargin, bounds) == Coverage::Full, "outward rounding failed");

    const Box atEdge{3, 5, 15, 20};
    const Box outside{2.25L, 5, 15, 20};
    const auto nearPlan = plan(atEdge, DefaultMargin, domains);
    const auto outsidePlan = plan(outside, DefaultMargin, domains);
    require(nearPlan && outsidePlan && physical(*nearPlan, domains)[Left] == 2.5L
                && coverage(atEdge, DefaultMargin, physical(*nearPlan, domains)) == Coverage::MarginClipped
                && coverage(outside, DefaultMargin, physical(*outsidePlan, domains)) == Coverage::SelectionClipped,
            "device boundary coverage was not classified");
    std::cout << "boundary=margin-clipped outside=selection-clipped\n";

    const auto inexact = setEdge(device, Left, SANE_FIX(10.14));
    const auto readBack = readGeometry(device);
    const auto altered = physical(readBack, geometryDomains(device));
    const Box noMarginWanted{10.14L, altered[Top], altered[Right], altered[Bottom]};
    require((inexact.flags & SANE_INFO_INEXACT) && (inexact.flags & SANE_INFO_RELOAD_PARAMS)
                && readBack[Left] == inexact.returned && altered[Left] > noMarginWanted[Left]
                && coverage(noMarginWanted, 0, altered) == Coverage::SelectionClipped,
            "driver inexact read-back was not detected");
    std::cout << "inexact_request_mm=10.14 inexact_readback_mm=" << altered[Left]
              << " reload_params=1 coverage=selection-clipped\n";

    for (const auto edge : {Left, Top, Right, Bottom}) {
        setEdge(device, edge, (*requested)[edge]);
    }
    const auto acceptedWords = readGeometry(device);
    const auto accepted = physical(acceptedWords, geometryDomains(device));
    require(acceptedWords == requested && coverage(Interior, DefaultMargin, accepted) == Coverage::Full,
            "virtual backend changed planned coverage");
    std::cout << "accepted_mm=" << accepted[Left] << ',' << accepted[Top] << ','
              << accepted[Right] << ',' << accepted[Bottom] << " coverage=full\n";
    capture(device, accepted);
}

} // namespace
} // namespace NanoScanStudio

int main(int argc, char** argv)
{
    using namespace NanoScanStudio;
    std::cout << std::unitbuf << std::setprecision(7);
    try {
        require(argc == 2, "usage: probe-scanner-geometry math|virtual|inspect");
        const std::string_view action = argv[1];
        if (action == "math") {
            testTransforms();
        } else if (action == "virtual") {
            Session session;
            session.open("test:0");
            testVirtual(session.handle);
        } else {
            require(action == "inspect", "unknown action");
            const char* device = std::getenv("NANOSCAN_PROBE_DEVICE");
            require(device && *device, "set NANOSCAN_PROBE_DEVICE");
            Session session;
            session.open(device);
            inspect(session.handle);
        }
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}

// SPDX-License-Identifier: GPL-3.0-or-later
// Controlled SANE and spool faults injected only in the capture test's worker.
#include <sane/sane.h>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <dlfcn.h>
#include <fcntl.h>
#include <limits>
#include <signal.h>
#include <string_view>
#include <sys/statvfs.h>
#include <unistd.h>
#include <vector>

namespace {

std::string_view scenario()
{
    const char *name = std::getenv("NANOSCAN_CAPTURE_FIXTURE");
    return name ? name : "";
}

template <class Function>
Function next(const char *name)
{
    return reinterpret_cast<Function>(::dlsym(RTLD_NEXT, name));
}

// Synthetic rasters with options still supplied by the virtual backend.
SANE_Parameters virtualAreaRaster{};
std::atomic<bool> acquiringVirtualArea{false};
std::atomic<bool> pacedCancellation{false};
thread_local bool pacedDeviceThread = false;
std::atomic<int> frameIndex{-1};
std::atomic<int> canceled{0};
std::atomic<bool> interrupt{false};
int delivered = 0;
int writes = 0;
int multiPass = 0;
std::atomic<bool> multiCancelled{false};
std::vector<SANE_Byte> multiRaster;
constexpr char FastColor[] = "24bit Color[Fast]";
constexpr char ErrorDiffusion[] = "Gray (Error Diffusion)";
bool previewUsesFastMode = false;
bool usesErrorDiffusion = false;

bool planar()
{
    return scenario().starts_with("planes-");
}

bool workSize()
{
    return scenario().starts_with("memory-");
}

bool pacedAcquisition()
{
    return scenario() == "virtual-paced" || scenario() == "virtual-area-paced";
}

bool virtualShortArea()
{
    return scenario() == "virtual-area-short" || scenario() == "virtual-area-clipped"
        || scenario() == "virtual-area-multiscan";
}

bool multiScan()
{
    return scenario().starts_with("multiscan-") || scenario() == "virtual-area-multiscan";
}

void makeMultiRaster()
{
    const auto &raster = virtualAreaRaster;
    multiRaster.resize(size_t(raster.bytes_per_line) * raster.lines);
    const int channels = raster.format == SANE_FRAME_RGB ? 3 : 1;
    const int sampleBytes = raster.depth / 8;
    const double dx = (multiPass % 3 - 1) * 2.35;
    const double dy = (multiPass % 5 - 2) * 1.45;
    const bool flat = scenario() == "multiscan-unreliable"
        || (scenario() == "multiscan-reject" && multiPass == 2);
    for (int row = 0; row < raster.lines; ++row) {
        const double y = row - dy;
        auto *line = multiRaster.data() + size_t(row) * raster.bytes_per_line;
        for (int column = 0; column < raster.pixels_per_line; ++column) {
            const double x = column - dx;
            const double tone = 117 + 29 * std::sin(x * 0.132 + y * 0.207)
                + 25 * std::cos(x * 0.19 - y * 0.24 + std::sin(y * 0.063))
                + 14 * std::sin(x * x * 0.00006 + y * y * 0.00022 + x * 0.042)
                + 9 * std::sin(x * 0.48 - y * 0.35);
            for (int c = 0; c < channels; ++c) {
                const double value = flat ? 127 : tone + c * 8;
                auto *sample = line + (column * channels + c) * sampleBytes;
                if (raster.depth == 8) {
                    *sample = SANE_Byte(std::lround(value));
                } else {
                    const auto word = uint16_t(std::lround(value * 257));
                    std::memcpy(sample, &word, sizeof(word));
                }
            }
        }
    }
}

SANE_Status estimateShortArea(SANE_Handle handle, SANE_Parameters *parameters)
{
    const auto status = next<decltype(&sane_get_parameters)>("sane_get_parameters")(handle, parameters);
    if (status != SANE_STATUS_GOOD)
        return status;
    const int width = std::max(16, parameters->pixels_per_line - 24);
    const int height = std::max(1, parameters->lines - 24);
    *parameters = {SANE_FRAME_RGB, SANE_TRUE, width * 3, width,
                   scenario() == "virtual-area-clipped" ? std::min(height, 955) : height, 8};
    return SANE_STATUS_GOOD;
}

bool virtualAcquisition()
{
    return scenario().empty() || scenario() == "direct-only" || scenario() == "unreachable"
        || scenario() == "virtual-paced" || scenario().starts_with("virtual-area-")
        || scenario().starts_with("virtual-preview-")
        || scenario().starts_with("source-") || scenario() == "profile-depth-eight";
}

void mark(const char *event, bool append = false)
{
    const auto *cache = std::getenv("XDG_CACHE_HOME");
    if (!cache)
        return;
    char name[4096];
    const int size = std::snprintf(name, sizeof(name), "%s/%s", cache, event);
    if (size <= 0 || size >= int(sizeof(name)))
        return;
    const int flags = O_CREAT | O_WRONLY | O_CLOEXEC | O_NOFOLLOW;
    const int fd = ::open(name, append ? flags | O_APPEND : flags, 0600);
    if (fd >= 0) {
        if (append && ::write(fd, ".", 1) != 1)
            std::abort();
        ::close(fd);
    }
}

SANE_Status waitForCancellation()
{
    mark("driver-waiting");
    while (!interrupt)
        ::usleep(1000);
    return SANE_STATUS_CANCELLED;
}

[[noreturn]] void hang()
{
    for (;;)
        ::pause();
}

bool coop()
{
    return scenario() == "cancel-start" || scenario() == "cancel-read" || scenario() == "planes-cancel";
}

int frameBytes()
{
    if (workSize())
        return scenario() == "memory-large" ? 64 * 1024 * 1024 : 1024 * 1024;
    if (scenario() == "samples")
        return 36;
    if (scenario() == "one-bit-rgb")
        return 16;
    if (scenario() == "partial-row" || (scenario() == "partial-once" && canceled == 0))
        return 15;
    if (scenario() == "overlong")
        return 17;
    if (scenario() == "empty")
        return 0;
    if (scenario() == "planes-different" && frameIndex == 1)
        return 8;
    if (scenario() == "slow-unknown")
        return 4096 * 15;
    if (scenario() == "cancel-read" || scenario() == "blocked-cancel" || scenario() == "ignored-cancel"
        || scenario() == "capture-crash" || scenario() == "device-lost")
        return 2 * 4096;
    return scenario().starts_with("disk-") || scenario() == "stall" ? 256 * 1024 : 16;
}

bool spool(int fd)
{
    char link[64];
    std::snprintf(link, sizeof(link), "/proc/self/fd/%d", fd);
    char path[4096];
    const auto length = ::readlink(link, path, sizeof(path));
    return length > 0 && std::string_view(path, length).ends_with("/source.part");
}

} // namespace

extern "C" SANE_Status sane_get_devices(const SANE_Device ***devices, SANE_Bool localOnly)
{
    if (scenario() == "direct-only" || scenario() == "unreachable")
        ::raise(SIGKILL);
    return next<decltype(&sane_get_devices)>("sane_get_devices")(devices, localOnly);
}

extern "C" const SANE_Option_Descriptor *sane_get_option_descriptor(SANE_Handle handle, SANE_Int index)
{
    const auto *descriptor = next<decltype(&sane_get_option_descriptor)>("sane_get_option_descriptor")(handle, index);
    if (descriptor && scenario().starts_with("virtual-preview-")) {
        if (descriptor->type == SANE_TYPE_GROUP && descriptor->title
            && std::string_view(descriptor->title) == "Scan Mode") {
            thread_local SANE_Option_Descriptor group;
            group = *descriptor;
            group.title = "Mode";
            return &group;
        }
        if (descriptor->name && std::string_view(descriptor->name) == "mode") {
            static const SANE_String_Const fastChoices[]{"Gray", "Color", FastColor, nullptr};
            static const SANE_String_Const grayChoices[]{"Gray", nullptr};
            thread_local SANE_Option_Descriptor mode;
            mode = *descriptor;
            if (scenario() == "virtual-preview-fast") {
                mode.constraint.string_list = fastChoices;
                mode.size = sizeof(FastColor);
            } else if (scenario() == "virtual-preview-gray-only") {
                mode.constraint.string_list = grayChoices;
            }
            return &mode;
        }
    }
    if (scenario() == "profile-depth-eight" && descriptor && descriptor->name
        && std::string_view(descriptor->name) == "depth") {
        static const SANE_Word choices[]{1, 8};
        thread_local SANE_Option_Descriptor limited;
        limited = *descriptor;
        limited.constraint_type = SANE_CONSTRAINT_WORD_LIST;
        limited.constraint.word_list = choices;
        return &limited;
    }
    if (scenario() == "multiscan-modes" && descriptor && descriptor->name
        && std::string_view(descriptor->name) == "mode") {
        static const SANE_String_Const choices[]{"Gray", "Color", ErrorDiffusion, nullptr};
        thread_local SANE_Option_Descriptor mode;
        mode = *descriptor;
        mode.constraint.string_list = choices;
        mode.size = sizeof(ErrorDiffusion);
        return &mode;
    }
    if (scenario() == "source-bed-only" && descriptor && descriptor->name
        && std::string_view(descriptor->name) == "source") {
        static const SANE_String_Const choices[]{"Flatbed", nullptr};
        thread_local SANE_Option_Descriptor bed;
        bed = *descriptor;
        bed.constraint.string_list = choices;
        return &bed;
    }
    return descriptor;
}

extern "C" SANE_Status sane_control_option(SANE_Handle handle, SANE_Int index, SANE_Action action,
                                             void *value, SANE_Int *info)
{
    const auto control = next<decltype(&sane_control_option)>("sane_control_option");
    if (scenario() == "multiscan-modes") {
        const auto *descriptor = sane_get_option_descriptor(handle, index);
        if (descriptor && descriptor->name && std::string_view(descriptor->name) == "mode") {
            if (action == SANE_ACTION_GET_VALUE && usesErrorDiffusion) {
                std::strcpy(static_cast<char *>(value), ErrorDiffusion);
                return SANE_STATUS_GOOD;
            }
            if (action == SANE_ACTION_SET_VALUE) {
                const bool diffusion = std::strcmp(static_cast<const char *>(value), ErrorDiffusion) == 0;
                char gray[] = "Gray";
                const auto status = control(handle, index, action, diffusion ? gray : value, info);
                if (status == SANE_STATUS_GOOD)
                    usesErrorDiffusion = diffusion;
                return status;
            }
        }
    }
    if (scenario() == "virtual-preview-fast") {
        const auto *descriptor = sane_get_option_descriptor(handle, index);
        if (descriptor && descriptor->name && std::string_view(descriptor->name) == "mode") {
            if (action == SANE_ACTION_GET_VALUE && previewUsesFastMode) {
                std::strcpy(static_cast<char *>(value), FastColor);
                return SANE_STATUS_GOOD;
            }
            if (action == SANE_ACTION_SET_VALUE) {
                const bool fast = std::strcmp(static_cast<const char *>(value), FastColor) == 0;
                char color[] = "Color";
                const auto status = control(handle, index, action, fast ? color : value, info);
                if (status != SANE_STATUS_GOOD)
                    return status;
                previewUsesFastMode = fast;
                if (fast) {
                    SANE_Word count = 0;
                    if (control(handle, 0, SANE_ACTION_GET_VALUE, &count, nullptr) == SANE_STATUS_GOOD) {
                        for (int i = 1; i < count; ++i) {
                            const auto *option = sane_get_option_descriptor(handle, i);
                            if (option && option->name && std::string_view(option->name) == "depth") {
                                SANE_Word depth = 8;
                                control(handle, i, SANE_ACTION_SET_VALUE, &depth, nullptr);
                                break;
                            }
                        }
                    }
                }
                return status;
            }
        }
    }
    if (action == SANE_ACTION_SET_VALUE && (scenario() == "source-adjusted" || scenario() == "source-reject")) {
        const auto *option = sane_get_option_descriptor(handle, index);
        if (option && option->name && std::string_view(option->name) == "source"
            && std::strcmp(static_cast<const char *>(value), "Automatic Document Feeder") == 0) {
            if (scenario() == "source-reject")
                return SANE_STATUS_INVAL;
            std::strcpy(static_cast<char *>(value), "Flatbed");
            const auto result = control(handle, index, action, value, info);
            if (info && result == SANE_STATUS_GOOD)
                *info |= SANE_INFO_INEXACT;
            return result;
        }
    }
    if (action == SANE_ACTION_GET_VALUE && acquiringVirtualArea && scenario() == "virtual-area-unmapped") {
        const auto *descriptor = sane_get_option_descriptor(handle, index);
        if (descriptor && descriptor->name && descriptor->type == SANE_TYPE_FIXED
            && std::string_view(descriptor->name) == "tl-x") {
            // The virtual driver may reject GET_VALUE during acquisition.
            // Simulate a driver that reports a changed active near edge.
            *static_cast<SANE_Word *>(value) = SANE_FIX(2);
            return SANE_STATUS_GOOD;
        }
    }
    if (action == SANE_ACTION_SET_VALUE && scenario().starts_with("virtual-area-")) {
        const auto *descriptor = sane_get_option_descriptor(handle, index);
        if (descriptor && descriptor->name && descriptor->type == SANE_TYPE_FIXED) {
            const std::string_view name(descriptor->name);
            auto &word = *static_cast<SANE_Word *>(value);
            if (scenario() == "virtual-area-restore-failure" && name == "resolution" && word == SANE_FIX(50))
                return SANE_STATUS_INVAL;
            const bool limited = scenario() == "virtual-area-uncovered"
                || (scenario() == "virtual-area-larger" && word < SANE_FIX(200));
            if (limited && name == "br-x" && word > SANE_FIX(40)) {
                word = SANE_FIX(40);
                const auto status = control(handle, index, action, value, info);
                if (status == SANE_STATUS_GOOD && info)
                    *info |= SANE_INFO_INEXACT;
                return status;
            }
        }
    }
    return control(handle, index, action, value, info);
}

extern "C" SANE_Status sane_open(SANE_String_Const name, SANE_Handle *handle)
{
    if (scenario() == "unreachable")
        return SANE_STATUS_INVAL;
    const auto result = next<decltype(&sane_open)>("sane_open")(name, handle);
    const bool feederDefault = scenario() == "source-adf-default";
    const bool limitedDepth = scenario() == "profile-depth-eight";
    if (result == SANE_STATUS_GOOD && (feederDefault || limitedDepth)) {
        SANE_Word count = 0;
        const auto control = next<decltype(&sane_control_option)>("sane_control_option");
        if (control(*handle, 0, SANE_ACTION_GET_VALUE, &count, nullptr) == SANE_STATUS_GOOD) {
            for (SANE_Int n = 1; n < count; ++n) {
                const auto *descriptor = sane_get_option_descriptor(*handle, n);
                if (descriptor && descriptor->name) {
                    if (feederDefault && std::string_view(descriptor->name) == "source") {
                        char feeder[] = "Automatic Document Feeder";
                        control(*handle, n, SANE_ACTION_SET_VALUE, feeder, nullptr);
                    }
                    if (limitedDepth && std::string_view(descriptor->name) == "depth") {
                        SANE_Word depth = 8;
                        control(*handle, n, SANE_ACTION_SET_VALUE, &depth, nullptr);
                    }
                }
            }
        }
    }
    return result;
}

extern "C" SANE_Status sane_start(SANE_Handle handle)
{
    if (multiScan()) {
        const auto status = virtualShortArea() ? estimateShortArea(handle, &virtualAreaRaster)
            : next<decltype(&sane_get_parameters)>("sane_get_parameters")(handle, &virtualAreaRaster);
        if (status != SANE_STATUS_GOOD)
            return status;
        if (virtualShortArea()) {
            virtualAreaRaster.pixels_per_line = (virtualAreaRaster.pixels_per_line + 15) / 16 * 16;
            virtualAreaRaster.bytes_per_line = virtualAreaRaster.pixels_per_line * 3;
        }
        if (virtualAreaRaster.lines <= 0 || virtualAreaRaster.pixels_per_line <= 0
            || (virtualAreaRaster.depth != 8 && virtualAreaRaster.depth != 16))
            return SANE_STATUS_INVAL;
        ++multiPass;
        multiCancelled = false;
        mark("multiscan-captures", true);
        if (scenario() == "multiscan-fail" && multiPass == 3)
            return SANE_STATUS_IO_ERROR;
        delivered = 0;
        makeMultiRaster();
        acquiringVirtualArea = true;
        ::usleep(110000);
        return multiCancelled ? SANE_STATUS_CANCELLED : SANE_STATUS_GOOD;
    }
    if (scenario() == "virtual-area-unmapped") {
        SANE_Word dpi = 0;
        SANE_Word count = 0;
        if (sane_control_option(handle, 0, SANE_ACTION_GET_VALUE, &count, nullptr) != SANE_STATUS_GOOD)
            return SANE_STATUS_INVAL;
        for (int i = 1; i < count; ++i) {
            const auto *descriptor = sane_get_option_descriptor(handle, i);
            if (descriptor && descriptor->name && std::string_view(descriptor->name) == "resolution") {
                if (sane_control_option(handle, i, SANE_ACTION_GET_VALUE, &dpi, nullptr) != SANE_STATUS_GOOD)
                    return SANE_STATUS_INVAL;
                break;
            }
        }
        if (dpi != SANE_FIX(100) && dpi != SANE_FIX(50))
            return SANE_STATUS_INVAL;
        const int width = dpi == SANE_FIX(100) ? 787 : 393;
        virtualAreaRaster = {SANE_FRAME_RGB, SANE_TRUE, width * 3, width, width, 8};
        acquiringVirtualArea = true;
        delivered = 0;
        return SANE_STATUS_GOOD;
    }
    if (virtualShortArea()) {
        const auto status = estimateShortArea(handle, &virtualAreaRaster);
        if (status != SANE_STATUS_GOOD)
            return status;
        virtualAreaRaster.pixels_per_line = (virtualAreaRaster.pixels_per_line + 15) / 16 * 16;
        virtualAreaRaster.bytes_per_line = virtualAreaRaster.pixels_per_line * 3;
        acquiringVirtualArea = true;
        delivered = 0;
        mark("area-captures", true);
        ::usleep(120000);
        return SANE_STATUS_GOOD;
    }
    if (virtualAcquisition()) {
        if (scenario().starts_with("virtual-preview-")) {
            mark("preview-captures", true);
            if (previewUsesFastMode)
                mark("preview-fast-capture");
        }
        if (pacedAcquisition()) {
            pacedDeviceThread = true;
            pacedCancellation = false;
        }
        return next<decltype(&sane_start)>("sane_start")(handle);
    }
    ++frameIndex;
    delivered = 0;
    if (scenario() == "planes-missing" && frameIndex == 2)
        return SANE_STATUS_IO_ERROR;
    if (!canceled && (scenario() == "cancel-start" || (scenario() == "planes-cancel" && frameIndex == 1)))
        return waitForCancellation();
    return SANE_STATUS_GOOD;
}

extern "C" SANE_Status sane_get_parameters(SANE_Handle handle, SANE_Parameters *parameters)
{
    if (acquiringVirtualArea) {
        *parameters = virtualAreaRaster;
        return SANE_STATUS_GOOD;
    }
    if (virtualShortArea())
        return estimateShortArea(handle, parameters);
    if (virtualAcquisition() || multiScan())
        return next<decltype(&sane_get_parameters)>("sane_get_parameters")(handle, parameters);
    *parameters = {SANE_FRAME_GRAY, SANE_TRUE, 8, 8, 2, 8};
    if (planar()) {
        constexpr SANE_Frame Order[]{SANE_FRAME_BLUE, SANE_FRAME_RED, SANE_FRAME_GREEN};
        parameters->format = Order[std::max(0, frameIndex.load()) % 3];
        parameters->last_frame = frameIndex == 2;
        if (scenario() == "planes-duplicate" && frameIndex == 1)
            parameters->format = Order[0];
        if (scenario() == "planes-early-last" && frameIndex == 1)
            parameters->last_frame = SANE_TRUE;
        if (scenario() == "planes-different")
            parameters->lines = -1;
    } else if (scenario() == "samples") {
        *parameters = {SANE_FRAME_RGB, SANE_TRUE, 18, 3, 2, 16};
    } else if (scenario() == "one-bit-rgb") {
        *parameters = {SANE_FRAME_RGB, SANE_TRUE, 8, 9, 2, 1};
    } else if (scenario() == "partial-row" || scenario() == "partial-once") {
        parameters->lines = -1;
    } else if (scenario() == "invalid-width") {
        parameters->pixels_per_line = std::numeric_limits<int>::max();
    } else if (scenario() == "invalid-height") {
        parameters->lines = -2;
    } else if (scenario() == "invalid-stride") {
        parameters->bytes_per_line = 7;
    } else if (scenario() == "invalid-depth") {
        parameters->depth = 12;
    } else if (scenario() == "invalid-size") {
        parameters->lines = std::numeric_limits<int>::max();
        parameters->bytes_per_line = std::numeric_limits<int>::max();
    } else if (frameBytes() >= 4096 && scenario() != "slow-unknown") {
        *parameters = {SANE_FRAME_GRAY, SANE_TRUE, 4096, 4096, frameBytes() / 4096, 8};
    } else if (scenario() == "slow-unknown") {
        *parameters = {SANE_FRAME_GRAY, SANE_TRUE, 4096, 4096, -1, 8};
    }
    return SANE_STATUS_GOOD;
}

extern "C" SANE_Status sane_read(SANE_Handle handle, SANE_Byte *buffer, SANE_Int maximum, SANE_Int *length)
{
    if (multiScan()) {
        if (multiCancelled) {
            *length = 0;
            return SANE_STATUS_CANCELLED;
        }
        const int remaining = int(multiRaster.size()) - delivered;
        *length = std::min(maximum, remaining);
        if (!*length)
            return SANE_STATUS_EOF;
        std::memcpy(buffer, multiRaster.data() + delivered, *length);
        delivered += *length;
        return SANE_STATUS_GOOD;
    }
    if (acquiringVirtualArea) {
        *length = std::min(maximum, virtualAreaRaster.bytes_per_line * virtualAreaRaster.lines - delivered);
        if (!*length)
            return SANE_STATUS_EOF;
        std::memset(buffer, 0x7f, *length);
        delivered += *length;
        return SANE_STATUS_GOOD;
    }
    if (pacedAcquisition()) {
        const bool slower = scenario() == "virtual-paced";
        ::usleep(slower ? 15000 : 6000);
        if (pacedCancellation) {
            *length = 0;
            return SANE_STATUS_CANCELLED;
        }
        maximum = std::min(maximum, slower ? 512 : 32768);
    }
    if (virtualAcquisition())
        return next<decltype(&sane_read)>("sane_read")(handle, buffer, maximum, length);
    *length = 0;
    if (scenario() == "invalid-read-count") {
        *length = maximum + 1;
        return SANE_STATUS_GOOD;
    }
    if (scenario() == "eof-with-data") {
        *length = 1;
        return SANE_STATUS_EOF;
    }
    if (delivered) {
        if (scenario() == "stall")
            return SANE_STATUS_GOOD;
        if ((!canceled && scenario() == "cancel-read") || scenario() == "blocked-cancel")
            return waitForCancellation();
        if (scenario() == "ignored-cancel") {
            ::signal(SIGTERM, SIG_IGN);
            mark("driver-waiting");
            hang();
        }
        if (scenario() == "capture-crash")
            ::raise(SIGKILL);
        if (scenario() == "device-lost" && canceled)
            return SANE_STATUS_IO_ERROR;
    }
    if (delivered == frameBytes())
        return SANE_STATUS_EOF;
    if (scenario() == "slow-unknown")
        ::usleep(35000);
    const int chunk = scenario() == "samples" ? 5 : (workSize() ? maximum : 4096);
    *length = std::min({maximum, chunk, frameBytes() - delivered});
    if (scenario() == "samples") {
        constexpr unsigned short Samples[]{0x0001, 0x00ff, 0x0102, 0x13cd, 0xab05, 0xffff,
                                            0x0000, 0x8001, 0x7f01, 0x0100, 0x0101, 0xff00,
                                            0x3a05, 0x3a06, 0x3a07, 0x4023, 0x02fe, 0x013a};
        static_assert(sizeof(Samples) == 36);
        std::memcpy(buffer, reinterpret_cast<const SANE_Byte *>(Samples) + delivered, *length);
    } else {
        std::memset(buffer, 0xa5 + frameIndex, *length);
    }
    delivered += *length;
    return SANE_STATUS_GOOD;
}

extern "C" void sane_cancel(SANE_Handle handle)
{
    if (multiScan()) {
        multiCancelled = true;
        const bool ended = acquiringVirtualArea.exchange(false);
        if (ended && scenario() == "multiscan-drift" && multiPass == 3) {
            const auto control = next<decltype(&sane_control_option)>("sane_control_option");
            SANE_Word options = 0;
            if (control(handle, 0, SANE_ACTION_GET_VALUE, &options, nullptr) == SANE_STATUS_GOOD) {
                for (int i = 1; i < options; ++i) {
                    const auto *descriptor = sane_get_option_descriptor(handle, i);
                    if (descriptor && descriptor->name && std::string_view(descriptor->name) == "read-limit") {
                        SANE_Word limit = SANE_TRUE;
                        control(handle, i, SANE_ACTION_SET_VALUE, &limit, nullptr);
                        break;
                    }
                }
            }
        }
        return;
    }
    if (scenario() == "virtual-area-unmapped" || virtualShortArea()) {
        acquiringVirtualArea = false;
        return;
    }
    if (virtualAcquisition()) {
        // A cancellation during the artificial delay must not cancel the
        // real handle and then enter sane_read on it. Let the device thread
        // unwind the paced read and cancel the real handle during cleanup.
        if (pacedAcquisition() && !pacedDeviceThread) {
            pacedCancellation = true;
            return;
        }
        next<decltype(&sane_cancel)>("sane_cancel")(handle);
        return;
    }
    if (scenario() == "ignored-cancel") {
        mark("cancel-ignored");
        return;
    }
    interrupt = true;
    if (scenario() == "blocked-cancel")
        hang();
    if (coop() && !canceled) {
        ::usleep(120000);
        mark("cancel-returned");
    }
    frameIndex = -1;
    ++canceled;
}

extern "C" int fstatvfs(int fd, struct statvfs *result) noexcept
{
    const int code = next<decltype(&fstatvfs)>("fstatvfs")(fd, result);
    if (!code && (scenario() == "disk-space" || (scenario() == "disk-space-mid" && writes >= 1))
        && spool(fd))
        result->f_bavail = 0;
    return code;
}

extern "C" ssize_t write(int fd, const void *bytes, size_t count)
{
    const auto realWrite = next<decltype(&write)>("write");
    if (scenario().starts_with("disk-") && spool(fd)) {
        ++writes;
        if (scenario() == "disk-io" || scenario() == "disk-quota" || scenario() == "disk-full") {
            errno = scenario() == "disk-io" ? EIO : scenario() == "disk-quota" ? EDQUOT : ENOSPC;
            return -1;
        }
        if (scenario() == "disk-short")
            return realWrite(fd, bytes, count / 2);
    }
    return realWrite(fd, bytes, count);
}

extern "C" int fsync(int fd)
{
    if (scenario() == "disk-sync" && spool(fd)) {
        errno = EIO;
        return -1;
    }
    return next<decltype(&fsync)>("fsync")(fd);
}

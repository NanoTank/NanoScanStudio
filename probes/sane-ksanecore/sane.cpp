// SPDX-License-Identifier: GPL-3.0-or-later
#include "probe.h"

#include <sane/sane.h>
#include <sane/saneopts.h>

#include <array>
#include <cstring>
#include <vector>

namespace NanoScanStudio {
namespace {

void check(SANE_Status status, const char* operation)
{
    if (status != SANE_STATUS_GOOD) {
        std::cerr << operation << "_status=" << status << '\n';
        throw std::runtime_error(operation);
    }
}

struct Library {
    SANE_Int version = 0;
    Library() { check(sane_init(&version, nullptr), "init"); }
    ~Library() { sane_exit(); }
};

struct Device {
    SANE_Handle handle = nullptr;
    ~Device()
    {
        if (handle) {
            sane_close(handle);
        }
    }
};

SANE_Int optionCount(SANE_Handle device)
{
    SANE_Word count = 0;
    check(sane_control_option(device, 0, SANE_ACTION_GET_VALUE, &count, nullptr), "option_count");
    return count;
}

SANE_Int findOption(SANE_Handle device, std::string_view name)
{
    const auto count = optionCount(device);
    for (SANE_Int index = 1; index < count; ++index) {
        const auto* descriptor = sane_get_option_descriptor(device, index);
        if (descriptor && descriptor->name && name == descriptor->name) {
            return index;
        }
    }
    return 0;
}

bool active(SANE_Handle device, SANE_Int index)
{
    const auto* descriptor = index ? sane_get_option_descriptor(device, index) : nullptr;
    return descriptor && SANE_OPTION_IS_ACTIVE(descriptor->cap);
}

SANE_Int setOption(SANE_Handle device, std::string_view name, void* value)
{
    const auto index = findOption(device, name);
    require(active(device, index), "virtual option unavailable");
    SANE_Int flags = 0;
    check(sane_control_option(device, index, SANE_ACTION_SET_VALUE, value, &flags), "set_option");
    return flags;
}

void options(SANE_Handle device)
{
    const auto count = optionCount(device);
    int readable = 0;
    int readFailures = 0;
    for (SANE_Int index = 1; index < count; ++index) {
        const auto* descriptor = sane_get_option_descriptor(device, index);
        if (!descriptor || !SANE_OPTION_IS_ACTIVE(descriptor->cap)
            || !(descriptor->cap & SANE_CAP_SOFT_DETECT) || descriptor->size <= 0) {
            continue;
        }
        std::vector<SANE_Word> value((descriptor->size + sizeof(SANE_Word) - 1) / sizeof(SANE_Word));
        ++readable;
        readFailures += sane_control_option(device, index, SANE_ACTION_GET_VALUE, value.data(), nullptr)
            != SANE_STATUS_GOOD;
    }
    std::cout << "descriptors=" << count - 1 << " readable=" << readable
              << " read_failures=" << readFailures
              << " resolution=" << active(device, findOption(device, SANE_NAME_SCAN_RESOLUTION))
              << " source=" << active(device, findOption(device, SANE_NAME_SCAN_SOURCE))
              << " mode=" << active(device, findOption(device, SANE_NAME_SCAN_MODE))
              << " depth=" << active(device, findOption(device, SANE_NAME_BIT_DEPTH))
              << " geometry=" << active(device, findOption(device, SANE_NAME_SCAN_BR_X)) << '\n';
}

void scan(SANE_Handle device, Action action)
{
    const auto before = active(device, findOption(device, "read-limit-size"));
    SANE_Word enabled = SANE_TRUE;
    const auto flags = setOption(device, "read-limit", &enabled);
    const auto after = active(device, findOption(device, "read-limit-size"));
    std::cout << "reload_options=" << bool(flags & SANE_INFO_RELOAD_OPTIONS)
              << " dependent_before=" << before << " dependent_after=" << after << '\n';
    require(!before && after && (flags & SANE_INFO_RELOAD_OPTIONS), "missing option activation");
    if (action == Action::Cancel) {
        // Keep the synthetic producer busy long enough to cancel after data arrives.
        SANE_Word resolution = SANE_FIX(300);
        setOption(device, SANE_NAME_SCAN_RESOLUTION, &resolution);
    }
    if (action == Action::ReadError) {
        std::array<char, 128> error{};
        std::strcpy(error.data(), "SANE_STATUS_IO_ERROR");
        setOption(device, "read-return-value", error.data());
    }

    check(sane_start(device), "start");
    SANE_Parameters parameters{};
    check(sane_get_parameters(device, &parameters), "parameters");
    require(parameters.format == SANE_FRAME_RGB && parameters.last_frame && parameters.depth == 16,
            "expected one 16-bit RGB frame");
    require(parameters.pixels_per_line > 0 && parameters.lines > 0 && parameters.bytes_per_line > 0,
            "invalid image dimensions");
    std::cout << "width=" << parameters.pixels_per_line << " height=" << parameters.lines
              << " channel_bits=" << parameters.depth << '\n';
    const auto expected = std::int64_t(parameters.lines) * parameters.bytes_per_line;
    std::array<SANE_Byte, 32768> buffer{};
    Fingerprint fingerprint;
    std::int64_t total = 0;
    int progress = 0;
    bool canceled = false;
    SANE_Status status;
    do {
        SANE_Int size = 0;
        status = sane_read(device, buffer.data(), buffer.size(), &size);
        require(size >= 0 && std::size_t(size) <= buffer.size(), "invalid read size");
        for (int index = 0; index < size; ++index) {
            fingerprint.addByte(buffer[index]);
        }
        if (size > 0) {
            total += size;
            ++progress;
        }
        if (action == Action::Cancel && size > 0 && !canceled) {
            sane_cancel(device);
            canceled = true;
        }
    } while (status == SANE_STATUS_GOOD);
    sane_cancel(device);
    std::cout << "read_status=" << status << " bytes=" << total
              << " progress_updates=" << progress << " percent=" << total * 100 / expected << '\n';
    if (action == Action::Image) {
        require(status == SANE_STATUS_EOF && total == expected, "incomplete frame");
        require(parameters.bytes_per_line == std::int64_t(parameters.pixels_per_line) * 6,
                "expected tightly packed fixture rows");
        std::cout << "rgb_fingerprint=" << fingerprint.value
                  << " samples_with_different_bytes=" << fingerprint.samplesWithDifferentBytes << '\n';
    } else if (action == Action::Cancel) {
        require(canceled && status == SANE_STATUS_CANCELLED && total < expected, "expected cancellation");
    } else {
        require(status == SANE_STATUS_IO_ERROR, "expected I/O error");
    }
}

int run(const Request& request)
{
    const auto start = Clock::now();
    Library library;
    std::cout << "init_ms=" << elapsedMs(start) << " sane_version="
              << SANE_VERSION_MAJOR(library.version) << '.' << SANE_VERSION_MINOR(library.version)
              << '.' << SANE_VERSION_BUILD(library.version) << '\n';
    if (request.action == Action::Discover) {
        const SANE_Device** devices = nullptr;
        const auto discovery = Clock::now();
        const auto status = sane_get_devices(&devices, SANE_FALSE);
        const auto duration = elapsedMs(discovery);
        check(status, "discover");
        int count = 0;
        while (devices[count]) {
            ++count;
        }
        std::cout << "discover_ms=" << duration << " devices=" << count << '\n';
        return 0;
    }

    const int sessions = request.action == Action::Options ? 2 : 1;
    for (int session = 0; session < sessions; ++session) {
        Device device;
        const auto opening = Clock::now();
        const auto status = sane_open(request.device, &device.handle);
        std::cout << "open_ms=" << elapsedMs(opening) << " open_status=" << status << '\n';
        if (request.action == Action::OpenError) {
            require(status != SANE_STATUS_GOOD, "invalid device opened");
            break;
        }
        check(status, "open");
        if (request.action == Action::Options) {
            options(device.handle);
            std::cout << "ready_ms=" << elapsedMs(opening) << '\n';
        } else {
            scan(device.handle, request.action);
        }
    }
    return 0;
}

} // namespace
} // namespace NanoScanStudio

int main(int argc, char** argv)
{
    std::cout << std::unitbuf;
    try {
        return NanoScanStudio::run(NanoScanStudio::request(argc, argv));
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}

// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <string_view>

namespace NanoScanStudio {

using Clock = std::chrono::steady_clock;

inline double elapsedMs(Clock::time_point start)
{
    return std::chrono::duration<double, std::milli>(Clock::now() - start).count();
}

inline void require(bool condition, const char* message)
{
    if (!condition) {
        throw std::runtime_error(message);
    }
}

enum class Action { Discover, Options, Image, Cancel, ReadError, OpenError };

struct Request {
    Action action;
    const char* device;
};

inline Request request(int argc, char** argv)
{
    require(argc == 2, "usage: probe discover|options|image|cancel|read-error|open-error");
    const std::string_view action = argv[1];
    if (action == "discover") {
        return {Action::Discover, nullptr};
    }
    if (action == "options") {
        const char* device = std::getenv("NANOSCAN_PROBE_DEVICE");
        require(device && *device, "set NANOSCAN_PROBE_DEVICE for options");
        return {Action::Options, device};
    }
    if (action == "image") {
        return {Action::Image, "test:0"};
    }
    if (action == "cancel") {
        return {Action::Cancel, "test:0"};
    }
    if (action == "read-error") {
        return {Action::ReadError, "test:0"};
    }
    require(action == "open-error", "unknown action");
    return {Action::OpenError, "test:invalid-probe-device"};
}

// Fingerprint the sample stream for comparison. No image is persisted.
struct Fingerprint {
    std::uint64_t value = 14695981039346656037ull;
    std::uint64_t samplesWithDifferentBytes = 0;
    std::uint8_t firstByte = 0;
    bool awaitingSecondByte = false;

    void addByte(std::uint8_t byte)
    {
        value ^= byte;
        value *= 1099511628211ull;
        if (awaitingSecondByte) {
            samplesWithDifferentBytes += firstByte != byte;
        } else {
            firstByte = byte;
        }
        awaitingSecondByte = !awaitingSecondByte;
    }
};

} // namespace NanoScanStudio

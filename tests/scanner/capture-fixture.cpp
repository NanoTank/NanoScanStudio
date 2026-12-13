// SPDX-License-Identifier: GPL-3.0-or-later
// Controlled SANE and spool faults injected only in the capture test's worker.
#include <sane/sane.h>

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dlfcn.h>
#include <limits>
#include <string_view>
#include <sys/statvfs.h>
#include <unistd.h>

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

int frameIndex = -1;
int canceled = 0;
int delivered = 0;
int writes = 0;

bool planar()
{
    return scenario().starts_with("planes-");
}

bool workSize()
{
    return scenario().starts_with("memory-");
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

extern "C" SANE_Status sane_start(SANE_Handle handle)
{
    if (scenario().empty())
        return next<decltype(&sane_start)>("sane_start")(handle);
    ++frameIndex;
    delivered = 0;
    if (scenario() == "planes-missing" && frameIndex == 2)
        return SANE_STATUS_IO_ERROR;
    return SANE_STATUS_GOOD;
}

extern "C" SANE_Status sane_get_parameters(SANE_Handle handle, SANE_Parameters *parameters)
{
    if (scenario().empty())
        return next<decltype(&sane_get_parameters)>("sane_get_parameters")(handle, parameters);
    *parameters = {SANE_FRAME_GRAY, SANE_TRUE, 8, 8, 2, 8};
    if (planar()) {
        constexpr SANE_Frame Order[]{SANE_FRAME_BLUE, SANE_FRAME_RED, SANE_FRAME_GREEN};
        parameters->format = Order[frameIndex % 3];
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
    } else if (workSize() || scenario().starts_with("disk-") || scenario() == "stall") {
        *parameters = {SANE_FRAME_GRAY, SANE_TRUE, 4096, 4096, frameBytes() / 4096, 8};
    } else if (scenario() == "slow-unknown") {
        *parameters = {SANE_FRAME_GRAY, SANE_TRUE, 4096, 4096, -1, 8};
    }
    return SANE_STATUS_GOOD;
}

extern "C" SANE_Status sane_read(SANE_Handle handle, SANE_Byte *buffer, SANE_Int maximum, SANE_Int *length)
{
    if (scenario().empty())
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
    if (scenario() == "stall" && delivered)
        return SANE_STATUS_GOOD;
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
    if (scenario().empty()) {
        next<decltype(&sane_cancel)>("sane_cancel")(handle);
    } else {
        frameIndex = -1;
        ++canceled;
    }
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

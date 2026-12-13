// SPDX-License-Identifier: GPL-3.0-or-later
// Test interposer loaded only into an isolated scanner worker.
#include <sane/sane.h>

#include <array>
#include <cstdlib>
#include <cstring>
#include <dlfcn.h>
#include <string_view>
#include <unistd.h>

namespace {

bool mode(std::string_view expected)
{
    const auto *selected = std::getenv("NANOSCAN_SANE_FIXTURE");
    return selected && selected == expected;
}

[[noreturn]] void block()
{
    for (;;)
        ::pause();
}

SANE_Int arrayIndex = -1;
std::array<SANE_Word, 65536> largeArray{};

} // namespace

extern "C" SANE_Status sane_get_devices(const SANE_Device ***devices, SANE_Bool localOnly)
{
    if (mode("late-exit-hook"))
        std::atexit([] { ::_exit(91); });
    if (mode("reject-discovery")) {
        constexpr char Chatter[] = "simulated driver output\n";
        [[maybe_unused]] const auto written = ::write(STDOUT_FILENO, Chatter, sizeof(Chatter) - 1);
        return SANE_STATUS_IO_ERROR;
    }
    return reinterpret_cast<decltype(&sane_get_devices)>(::dlsym(RTLD_NEXT, "sane_get_devices"))(devices, localOnly);
}

extern "C" SANE_Status sane_open(SANE_String_Const name, SANE_Handle *handle)
{
    if (mode("block-open"))
        block();
    return reinterpret_cast<decltype(&sane_open)>(::dlsym(RTLD_NEXT, "sane_open"))(name, handle);
}

extern "C" void sane_exit()
{
    if (mode("slow-exit"))
        ::usleep(300000);
    reinterpret_cast<decltype(&sane_exit)>(::dlsym(RTLD_NEXT, "sane_exit"))();
}

extern "C" const SANE_Option_Descriptor *sane_get_option_descriptor(SANE_Handle handle, SANE_Int index)
{
    if (mode("block-options"))
        block();
    const auto next = reinterpret_cast<decltype(&sane_get_option_descriptor)>(
        ::dlsym(RTLD_NEXT, "sane_get_option_descriptor"));
    const auto *original = next(handle, index);
    if (mode("sparse-options") && original) {
        if (index == 0) {
            static SANE_Option_Descriptor count;
            count = *original;
            count.size = 0;
            count.cap = 0;
            return &count;
        }
        if (original->name && std::strcmp(original->name, "read-limit-size") == 0)
            return nullptr;
    }
    if (mode("large-array") && original && original->name
        && std::strcmp(original->name, "int-constraint-array") == 0) {
        static SANE_Option_Descriptor descriptor;
        descriptor = *original;
        descriptor.size = sizeof(largeArray);
        descriptor.constraint_type = SANE_CONSTRAINT_NONE;
        arrayIndex = index;
        return &descriptor;
    }
    return original;
}

extern "C" SANE_Status sane_control_option(SANE_Handle handle, SANE_Int index, SANE_Action action,
                                           void *value, SANE_Int *info)
{
    if (mode("large-array") && index == arrayIndex && action != SANE_ACTION_SET_AUTO) {
        if (action == SANE_ACTION_GET_VALUE)
            std::memcpy(value, largeArray.data(), sizeof(largeArray));
        else
            std::memcpy(largeArray.data(), value, sizeof(largeArray));
        if (info)
            *info = 0;
        return SANE_STATUS_GOOD;
    }
    return reinterpret_cast<decltype(&sane_control_option)>(::dlsym(RTLD_NEXT, "sane_control_option"))(
        handle, index, action, value, info);
}

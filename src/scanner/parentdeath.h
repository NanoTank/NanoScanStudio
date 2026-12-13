// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <signal.h>
#include <sys/prctl.h>
#include <unistd.h>

namespace NanoScanStudio {

// Also usable in QProcess's child modifier before exec.
inline bool armParentDeath(pid_t parent) noexcept
{
    return parent > 0
        && ::prctl(PR_SET_PDEATHSIG, static_cast<unsigned long>(SIGKILL), 0UL, 0UL, 0UL) == 0
        && ::getppid() == parent;
}

} // namespace NanoScanStudio

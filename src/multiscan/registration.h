// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "multiscan.h"

namespace NanoScanStudio::MultiScan::Detail {

Error registerPages(const std::vector<Capture::PageRef> &pages, int width, int height,
                    Status &status, Result &result);

} // namespace NanoScanStudio::MultiScan::Detail

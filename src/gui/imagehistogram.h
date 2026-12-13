// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "activejobstore.h"

#include <atomic>

namespace NanoScanStudio::ImageHistogram {

enum class Channel { Red, Green, Blue, Brightness, Gray };
using Bins = std::vector<quint64>;

struct Histogram
{
    quint64 pixels;
    int depth;
    std::array<Bins, 5> channels;

    bool isColor() const { return !bins(Channel::Red).empty(); }
    const Bins &bins(Channel channel) const { return channels[size_t(channel)]; }
};

using Result = std::shared_ptr<const Histogram>;
Result calculate(const Capture::Page &page, const std::atomic_bool &cancelled);

} // namespace NanoScanStudio::ImageHistogram

// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <iterator>
#include <optional>
#include <stdexcept>
#include <variant>
#include <vector>

namespace NanoScanStudio {

using Length = long double; // millimeters in a scanner-relative physical frame
using Raw = std::int32_t;    // SANE integer or 16.16 fixed-point word
using Box = std::array<Length, 4>;
using Words = std::array<Raw, 4>;
enum Edge { Left, Top, Right, Bottom };

constexpr Length MillimetersPerInch = 25.4L;
constexpr Length DefaultMargin = 1;

inline void require(bool condition, const char* message)
{
    if (!condition) {
        throw std::runtime_error(message);
    }
}

inline bool valid(Box box)
{
    return std::ranges::all_of(box, [](Length edge) { return std::isfinite(edge); })
        && box[Left] < box[Right] && box[Top] < box[Bottom];
}

inline Box expanded(Box box, Length margin)
{
    require(valid(box) && std::isfinite(margin) && margin >= 0, "invalid selection or margin");
    const Box result{box[Left] - margin, box[Top] - margin, box[Right] + margin, box[Bottom] + margin};
    require(valid(result), "expanded selection out of range");
    return result;
}

struct Grid {
    Raw minimum;
    Raw maximum;
    Raw step;
};

struct EdgeDomain {
    Length wordsPerMm;
    std::variant<Grid, std::vector<Raw>> allowed;

    Raw round(Length mm, bool endEdge) const
    {
        require(std::isfinite(wordsPerMm) && wordsPerMm > 0, "unknown physical scale");
        const Length target = mm * wordsPerMm;
        if (const auto* grid = std::get_if<Grid>(&allowed)) {
            require(grid->minimum <= grid->maximum && grid->step >= 0, "invalid coordinate grid");
            const std::int64_t first = grid->minimum;
            const std::int64_t step = std::max(Raw{1}, grid->step);
            const auto intervals = (std::int64_t(grid->maximum) - first) / step;
            const auto last = first + intervals * step;
            const auto index = (std::clamp(target, Length(first), Length(last)) - first) / step;
            const auto offset = static_cast<std::int64_t>(endEdge ? std::ceil(index) : std::floor(index));
            return static_cast<Raw>(first + offset * step);
        }

        const auto& list = std::get<std::vector<Raw>>(allowed);
        require(!list.empty() && std::ranges::is_sorted(list), "invalid coordinate list");
        if (endEdge) {
            const auto position = std::lower_bound(list.begin(), list.end(), target);
            return position == list.end() ? list.back() : *position;
        }
        const auto position = std::upper_bound(list.begin(), list.end(), target);
        return position == list.begin() ? list.front() : *std::prev(position);
    }
};

using Domains = std::array<std::optional<EdgeDomain>, 4>;

inline std::optional<Words> plan(Box selection, Length margin, const Domains& domains)
{
    const auto target = expanded(selection, margin);
    Words result{};
    for (std::size_t edge = 0; edge < result.size(); ++edge) {
        if (!domains[edge]) {
            return std::nullopt;
        }
        result[edge] = domains[edge]->round(target[edge], edge >= Right);
    }
    return result;
}

inline Box physical(Words words, const Domains& domains)
{
    Box result{};
    for (std::size_t edge = 0; edge < result.size(); ++edge) {
        require(domains[edge] && std::isfinite(domains[edge]->wordsPerMm)
                    && domains[edge]->wordsPerMm > 0, "unknown physical scale");
        result[edge] = words[edge] / domains[edge]->wordsPerMm;
    }
    return result;
}

enum class Coverage { Full, MarginClipped, SelectionClipped };

inline bool contains(Box outer, Box inner)
{
    return valid(outer) && outer[Left] <= inner[Left] && outer[Top] <= inner[Top]
        && outer[Right] >= inner[Right] && outer[Bottom] >= inner[Bottom];
}

inline Coverage coverage(Box selection, Length margin, Box accepted)
{
    const auto padded = expanded(selection, margin);
    if (!contains(accepted, selection)) {
        return Coverage::SelectionClipped;
    }
    return contains(accepted, padded) ? Coverage::Full : Coverage::MarginClipped;
}

struct AxisView {
    Length firstMm;
    Length lastMm;
    Length pixels; // pixel edges span [0, pixels]
    Length zoom;
    Length offset;

    Length toView(Length mm) const { return offset + (mm - firstMm) * pixels / (lastMm - firstMm) * zoom; }
    Length toPhysical(Length view) const { return firstMm + (view - offset) / zoom / pixels * (lastMm - firstMm); }
};

} // namespace NanoScanStudio

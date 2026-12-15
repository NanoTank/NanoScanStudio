// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "activejobstore.h"

#include <QFuture>

#include <atomic>

namespace NanoScanStudio::MultiScan {

enum class Error { None, Cancelled, IncompatibleInputs, SizeLimit, SourceRead, UnreliableAlignment, Storage };
enum class Alignment { Reference, Registered, Unreliable, LocallyInconsistent };

struct Sample
{
    Alignment alignment = Alignment::Unreliable;
    // Add this offset to an output coordinate to read the corresponding input.
    double dx = 0;
    double dy = 0;
    int agreeingPatches = 0;
    int matchedPatches = 0;
    int testedPatches = 0;
};

struct Coverage
{
    // Margins in pixels outside the rectangle supported by every registered scan.
    int left = 0;
    int top = 0;
    int right = 0;
    int bottom = 0;
};

struct Result
{
    Error error = Error::None;
    Capture::Problem storageProblem;
    Capture::PageRef page;
    int reference = -1;
    std::vector<Sample> samples;
    Coverage coverage;
    qint64 rejectedMeasurements = 0; // A measurement is one pixel from one scan.
};

struct Status
{
    std::atomic_bool cancelled = false;
    std::atomic_int progress = 0; // 0–1000, with 1000 reserved for a completed page.
};

struct Task
{
    QFuture<Result> result;
    std::shared_ptr<Status> status;
};

// Supply three or five independent captures made with identical settings.
// The caller supplies the same disk-backed store used for capture.
Task start(std::vector<Capture::PageRef> pages, std::shared_ptr<const Capture::JobStore> store);

} // namespace NanoScanStudio::MultiScan

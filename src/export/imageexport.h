// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "activejobstore.h"

#include <QFuture>

#include <atomic>

namespace NanoScanStudio::ImageExport {

enum class Format { Png, Tiff, Jpeg };
enum class Depth { Native, EightBit };
enum class Error { None, Cancelled, InvalidOptions, SizeLimit, SourceRead, Destination, DestinationChanged, Encode };

struct Options
{
    Format format = Format::Png;
    Depth depth = Depth::Native;
    int pngCompression = 6;
    bool tiffCompressed = true;
    int jpegQuality = 95;
    bool keepProfile = true;
};

struct Plan
{
    Error error = Error::None;
    int sourceDepth = 0;
    int outputDepth = 0;
    bool omitsResolution = false;
};

struct Destination
{
    QString path;
    // Identity observed before overwrite approval. An empty value requires an unused name.
    std::optional<std::array<quint64, 7>> existingFile;
};

struct Status
{
    std::atomic_bool cancelled = false;
    std::atomic_int progress = 0; // 0–1000, with 1000 reserved for a published file.
};

struct Task
{
    QFuture<Error> result;
    std::shared_ptr<Status> status;
};

Plan plan(const Capture::Page &page, const Options &options);
std::optional<Destination> inspectDestination(const QString &absolutePath);
Task start(Capture::PageRef page, Options options, Destination destination);

} // namespace NanoScanStudio::ImageExport

// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "imageexport.h"

#include <QList>

namespace NanoScanStudio::PdfExport {

struct Page
{
    Capture::PageRef source;
    int clockwiseTurns = 0;
};

struct Options
{
    bool jpeg = false;
    int jpegQuality = 95;
    bool keepProfile = true;
    std::optional<double> missingDpi;
};

struct Plan
{
    ImageExport::Error error = ImageExport::Error::None;
    int missingDpiPages = 0;
    int reducedPages = 0;
    int expandedPages = 0;
};

Plan plan(const QList<Page> &pages, const Options &options);
ImageExport::Task start(QList<Page> pages, Options options, ImageExport::Destination destination);

} // namespace NanoScanStudio::PdfExport

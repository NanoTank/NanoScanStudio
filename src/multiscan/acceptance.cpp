// SPDX-License-Identifier: GPL-3.0-or-later
#include "imageexport.h"
#include "multiscan.h"

#include <QCommandLineParser>
#include <QCoreApplication>
#include <QFile>
#include <QFileInfo>
#include <QTextStream>
#include <QThread>
#include <QThreadPool>

#include <png.h>

#include <algorithm>
#include <csignal>
#include <sys/stat.h>

namespace {

using namespace NanoScanStudio;
using namespace Qt::StringLiterals;

volatile std::sig_atomic_t interrupted = 0;

void interrupt(int)
{
    interrupted = 1;
}

class PngInput
{
public:
    PngInput() : m_png(png_create_read_struct(PNG_LIBPNG_VER_STRING, nullptr, fail, fail))
    {
        if (m_png)
            m_info = png_create_info_struct(m_png);
    }

    ~PngInput()
    {
        if (m_png)
            png_destroy_read_struct(&m_png, &m_info, nullptr);
    }

    bool header(QFile &file)
    {
        if (!m_info || setjmp(png_jmpbuf(m_png)))
            return false;
        png_set_read_fn(m_png, &file, readBytes);
        png_set_chunk_malloc_max(m_png, Capture::MaxIccProfileBytes);
        png_read_info(m_png, m_info);
        if (png_get_interlace_type(m_png, m_info) != PNG_INTERLACE_NONE
            || png_get_valid(m_png, m_info, PNG_INFO_tRNS))
            return false;
        const int color = png_get_color_type(m_png, m_info);
        if (color != PNG_COLOR_TYPE_GRAY && color != PNG_COLOR_TYPE_RGB)
            return false;
        if (color == PNG_COLOR_TYPE_GRAY && png_get_bit_depth(m_png, m_info) < 8)
            png_set_expand_gray_1_2_4_to_8(m_png);
        if (png_get_bit_depth(m_png, m_info) == 16 && Capture::byteOrder(16) == Capture::ByteOrder::LittleEndian)
            png_set_swap(m_png);
        png_read_update_info(m_png, m_info);
        return true;
    }

    bool metadata(Capture::Image &image, QByteArray &profile) const
    {
        const auto width = png_get_image_width(m_png, m_info);
        const auto height = png_get_image_height(m_png, m_info);
        const auto stride = png_get_rowbytes(m_png, m_info);
        const int depth = png_get_bit_depth(m_png, m_info);
        const auto format = png_get_color_type(m_png, m_info) == PNG_COLOR_TYPE_GRAY
            ? Capture::Format::Gray : Capture::Format::Rgb;
        if (stride == 0 || stride > 16 * 1024 * 1024 || height > Capture::MaxImageBytes / stride)
            return false;
        const qint64 bytes = qint64(stride) * height;
        image = {Capture::byteOrder(depth), {},
                 {{format, int(width), depth, int(stride), int(height), true, bytes}}, bytes};
        png_uint_32 x = 0, y = 0;
        int unit = 0;
        if (png_get_pHYs(m_png, m_info, &x, &y, &unit) && unit == PNG_RESOLUTION_METER) {
            if (x != 0)
                image.geometry.xDpi = x * 0.0254;
            if (y != 0)
                image.geometry.yDpi = y * 0.0254;
        }
        png_charp name = nullptr;
        png_bytep data = nullptr;
        png_uint_32 size = 0;
        int compression = 0;
        if (png_get_iCCP(m_png, m_info, &name, &compression, &data, &size)) {
            if (size > Capture::MaxIccProfileBytes)
                return false;
            profile = QByteArray(reinterpret_cast<const char *>(data), size);
        }
        return true;
    }

    bool read(char *row)
    {
        if (setjmp(png_jmpbuf(m_png)))
            return false;
        png_read_row(m_png, reinterpret_cast<png_bytep>(row), nullptr);
        return true;
    }

    bool finish()
    {
        if (setjmp(png_jmpbuf(m_png)))
            return false;
        png_read_end(m_png, nullptr);
        return true;
    }

private:
    static void fail(png_structp png, png_const_charp) { png_longjmp(png, 1); }

    static void readBytes(png_structp png, png_bytep buffer, png_size_t bytes)
    {
        auto &file = *static_cast<QFile *>(png_get_io_ptr(png));
        if (file.read(reinterpret_cast<char *>(buffer), bytes) != qint64(bytes))
            png_error(png, "Incomplete PNG data");
    }

    png_structp m_png;
    png_infop m_info = nullptr;
};

Capture::PageRef importPng(const QString &path, const Capture::JobStore &store,
                           std::vector<std::pair<dev_t, ino_t>> &inputFiles)
{
    QFile file(path);
    struct stat identity{};
    if (!QFileInfo(path).isFile() || !file.open(QIODevice::ReadOnly)
        || ::fstat(file.handle(), &identity) != 0 || !S_ISREG(identity.st_mode))
        return {};
    const auto key = std::pair(identity.st_dev, identity.st_ino);
    if (std::ranges::find(inputFiles, key) != inputFiles.end())
        return {};
    inputFiles.push_back(key);

    PngInput png;
    Capture::Image image;
    QByteArray profile;
    if (!png.header(file) || !png.metadata(image, profile))
        return {};
    Capture::Problem problem;
    const auto job = store.createJob(problem);
    if (!job)
        return {};
    auto writer = Capture::Writer::open(job->target(), problem);
    if (!writer || writer->checkSpace(image.bytes, Capture::Stage::Prepare).error != Capture::Error::None)
        return {};

    const auto &frame = image.frames.front();
    QByteArray row(frame.stride, Qt::Uninitialized);
    for (int y = 0; y < frame.height(); ++y) {
        if (interrupted || !png.read(row.data()))
            return {};
        for (int offset = 0; offset < row.size(); offset += Capture::BlockBytes) {
            if (writer->append(QByteArrayView(row).sliced(offset, std::min(int(row.size()) - offset,
                                                                        Capture::BlockBytes))).error != Capture::Error::None)
                return {};
        }
    }
    if (interrupted || !png.finish() || writer->finish(image.bytes).error != Capture::Error::None)
        return {};
    writer.reset();
    return job->validate(Capture::encodeImage(image), std::move(profile)).page;
}

template<typename Task>
auto waitFor(Task &task, QTextStream &log)
{
    int reported = -50;
    while (!task.result.isFinished()) {
        if (interrupted)
            task.status->cancelled.store(true, std::memory_order_relaxed);
        const int progress = task.status->progress.load(std::memory_order_relaxed);
        if (progress - reported >= 50) {
            log << "  " << progress / 10 << "%\n" << Qt::flush;
            reported = progress;
        }
        QThread::msleep(25);
    }
    return task.result.result();
}

const char *name(MultiScan::Alignment alignment)
{
    switch (alignment) {
    case MultiScan::Alignment::Reference: return "reference";
    case MultiScan::Alignment::Registered: return "registered";
    case MultiScan::Alignment::Unreliable: return "unreliable";
    case MultiScan::Alignment::LocallyInconsistent: return "locally inconsistent";
    }
    return "unknown";
}

const char *name(MultiScan::Error error)
{
    switch (error) {
    case MultiScan::Error::None: return "success";
    case MultiScan::Error::Cancelled: return "cancelled";
    case MultiScan::Error::IncompatibleInputs: return "incompatible inputs";
    case MultiScan::Error::SizeLimit: return "size limit";
    case MultiScan::Error::SourceRead: return "source read failure";
    case MultiScan::Error::UnreliableAlignment: return "no reliably registered majority";
    case MultiScan::Error::Storage: return "private storage failure";
    }
    return "unknown failure";
}

int run(const QCommandLineParser &parser, const QCommandLineOption &referenceOption)
{
    const auto arguments = parser.positionalArguments();
    QTextStream log(stderr);
    if (arguments.size() != 4 && arguments.size() != 6) {
        log << "Specify an output PNG and three or five input PNGs.\n";
        return 2;
    }
    const auto outputPath = QFileInfo(arguments.first()).absoluteFilePath();
    const auto output = ImageExport::inspectDestination(outputPath);
    std::optional<ImageExport::Destination> reference;
    if (parser.isSet(referenceOption)) {
        const auto referencePath = QFileInfo(parser.value(referenceOption)).absoluteFilePath();
        reference = ImageExport::inspectDestination(referencePath);
        if (!reference || reference->existingFile || referencePath == outputPath) {
            log << "The reference destination must be an unused, distinct path.\n";
            return 2;
        }
    }
    if (!output || output->existingFile) {
        log << "The output destination must be an unused path.\n";
        return 2;
    }

    Capture::Problem storage;
    const auto store = Capture::JobStore::create(storage);
    if (!store) {
        log << "Cannot open the private disk-backed capture store.\n";
        return 1;
    }
    std::vector<Capture::PageRef> pages;
    std::vector<std::pair<dev_t, ino_t>> inputFiles;
    for (qsizetype i = 1; i < arguments.size(); ++i) {
        log << "Reading input " << i << '\n' << Qt::flush;
        auto page = importPng(arguments[i], *store, inputFiles);
        if (!page) {
            log << (interrupted ? "Cancelled.\n" : "Cannot import input PNG (format, duplicate, or I/O error).\n");
            return interrupted ? 130 : 1;
        }
        pages.push_back(std::move(page));
    }

    log << "Registering and averaging\n";
    auto task = MultiScan::start(pages, store);
    const auto result = waitFor(task, log);
    QTextStream report(stdout);
    for (size_t i = 0; i < result.samples.size(); ++i) {
        const auto &sample = result.samples[i];
        report << "Input " << i + 1 << ": " << name(sample.alignment) << ", dx " << sample.dx
               << ", dy " << sample.dy << ", patches (agreeing/matched/tested) "
               << sample.agreeingPatches << '/' << sample.matchedPatches << '/' << sample.testedPatches << '\n';
    }
    if (result.error != MultiScan::Error::None || interrupted) {
        log << "Multi-sampling: " << name(interrupted ? MultiScan::Error::Cancelled : result.error) << '\n';
        return interrupted ? 130 : 1;
    }
    const auto &coverage = result.coverage;
    report << "Partial-coverage margins (left top right bottom): " << coverage.left << ' ' << coverage.top
           << ' ' << coverage.right << ' ' << coverage.bottom << '\n'
           << "Rejected pixel measurements: " << result.rejectedMeasurements << '\n' << Qt::flush;

    log << "Saving 16-bit PNG\n";
    auto exportTask = ImageExport::start(result.page, {}, *output);
    auto error = waitFor(exportTask, log);
    if (error == ImageExport::Error::None && reference && !interrupted) {
        log << "Saving reference PNG\n";
        exportTask = ImageExport::start(pages[result.reference], {}, *reference);
        error = waitFor(exportTask, log);
    }
    if (error != ImageExport::Error::None || interrupted) {
        log << (interrupted ? "Cancelled.\n" : "PNG export failed.\n");
        return interrupted ? 130 : 1;
    }
    return 0;
}

} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QCommandLineParser parser;
    parser.setApplicationDescription(u"Locally register and average three or five same-setting scan PNGs."_s);
    parser.addHelpOption();
    const QCommandLineOption reference(u"reference"_s, u"Save the chosen single scan for comparison."_s, u"PNG"_s);
    parser.addOption(reference);
    parser.addPositionalArgument(u"output"_s, u"Unused output PNG path."_s);
    parser.addPositionalArgument(u"inputs"_s, u"Three or five independent scan PNGs."_s, u"input input input [input input]"_s);
    parser.process(app);
    std::signal(SIGINT, interrupt);
    std::signal(SIGTERM, interrupt);
    int status = 1;
    try {
        status = run(parser, reference);
    } catch (const std::bad_alloc &) {
        QTextStream(stderr) << "Memory limit exceeded.\n";
    }
    QThreadPool::globalInstance()->waitForDone(); // Complete capture-store cleanup.
    return status;
}

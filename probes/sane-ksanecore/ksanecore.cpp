// SPDX-License-Identifier: GPL-3.0-or-later
#include "probe.h"

#include <KSaneCore/DeviceInformation>
#include <KSaneCore/Interface>
#include <KSaneCore/Option>
#include <ksanecore_version.h>

#include <QCoreApplication>
#include <QEventLoop>
#include <QImage>
#include <QLoggingCategory>

#include <algorithm>

namespace NanoScanStudio {
namespace {

using KSaneCore::Interface;
using KSaneCore::Option;

bool active(Option* option)
{
    return option && option->state() == Option::StateActive;
}

void options(Interface& scanner)
{
    const auto list = scanner.getOptionsList();
    const auto enabled = std::count_if(list.begin(), list.end(), active);
    std::cout << "option_objects=" << list.size() << " active=" << enabled
              << " resolution=" << active(scanner.getOption(Interface::ResolutionOption))
              << " source=" << active(scanner.getOption(Interface::SourceOption))
              << " mode=" << active(scanner.getOption(Interface::ScanModeOption))
              << " depth=" << active(scanner.getOption(Interface::BitDepthOption))
              << " geometry=" << active(scanner.getOption(Interface::BottomRightXOption)) << '\n';
}

void setOption(Option* option, const QVariant& value)
{
    require(active(option), "virtual option unavailable");
    if (option->value() != value) {
        require(option->setValue(value), "virtual option write failed");
    }
}

void reportImage(const QImage* image)
{
    require(image && !image->isNull() && image->format() == QImage::Format_RGBX64,
            "expected one 16-bit RGB image");
    Fingerprint fingerprint;
    for (int row = 0; row < image->height(); ++row) {
        const auto* pixels = reinterpret_cast<const QRgba64*>(image->constScanLine(row));
        for (int column = 0; column < image->width(); ++column) {
            const auto pixel = pixels[column];
            for (const auto sample : {pixel.red(), pixel.green(), pixel.blue()}) {
                fingerprint.addByte(std::uint8_t(sample));
                fingerprint.addByte(std::uint8_t(sample >> 8));
            }
        }
    }
    std::cout << "width=" << image->width() << " height=" << image->height()
              << " channel_bits=16 storage_bits=" << image->depth()
              << " rgb_fingerprint=" << fingerprint.value
              << " samples_with_different_bytes=" << fingerprint.samplesWithDifferentBytes << '\n';
}

void scan(Interface& scanner, Action action)
{
    // openDevice() applies library defaults. Restore the virtual fixture's
    // resolution and bit depth before comparing final scans.
    setOption(scanner.getOption(Interface::ResolutionOption), action == Action::Cancel ? 300 : 50);
    setOption(scanner.getOption(Interface::BitDepthOption), 16);
    auto* dependent = scanner.getOption(QStringLiteral("read-limit-size"));
    require(dependent, "dependent option unavailable");
    bool reloaded = false;
    const auto connection = QObject::connect(dependent, &Option::optionReloaded, &scanner,
                                             [&] { reloaded = true; });
    const auto before = active(dependent);
    setOption(scanner.getOption(QStringLiteral("read-limit")), true);
    const auto after = active(dependent);
    QObject::disconnect(connection);
    std::cout << "option_reloaded=" << reloaded
              << " dependent_before=" << before << " dependent_after=" << after << '\n';
    require(!before && after && reloaded, "missing option activation");
    if (action == Action::ReadError) {
        setOption(scanner.getOption(QStringLiteral("read-return-value")), QStringLiteral("SANE_STATUS_IO_ERROR"));
    }

    QEventLoop loop;
    int progressUpdates = 0;
    int highestProgress = -1;
    bool stopRequested = false;
    bool imageReady = false;
    auto status = Interface::ErrorGeneral;
    QObject::connect(&scanner, &Interface::scannedImageReady, &loop,
                     [&](const QImage&) { imageReady = true; });
    QObject::connect(&scanner, &Interface::scanProgress, &loop, [&](int percent) {
        ++progressUpdates;
        highestProgress = std::max(highestProgress, percent);
        if (action == Action::Cancel && percent >= 0 && !stopRequested) {
            stopRequested = true;
            scanner.stopScan();
        }
    });
    QObject::connect(&scanner, &Interface::scanFinished, &loop,
                     [&](Interface::ScanStatus result, const QString&) {
                         status = result;
                         loop.quit();
                     });
    scanner.startScan();
    loop.exec();
    std::cout << "scan_status=" << status << " progress_updates=" << progressUpdates
              << " highest_percent=" << highestProgress << " stop_requested=" << stopRequested
              << " image_ready=" << imageReady << '\n';
    if (action == Action::Image) {
        require(status == Interface::NoError && imageReady, "image scan failed");
        reportImage(scanner.scanImage());
    } else if (action == Action::Cancel) {
        require(stopRequested && status != Interface::ErrorGeneral && !imageReady,
                "expected cancellation without delivery of a complete image");
    } else {
        require(status == Interface::ErrorGeneral && !imageReady, "expected scan error");
    }
}

int run(const Request& request)
{
    const auto start = Clock::now();
    Interface scanner;
    std::cout << "init_ms=" << elapsedMs(start) << " ksanecore_headers=" << KSANECORE_VERSION_STRING
              << " qt_runtime=" << qVersion() << '\n';
    if (request.action == Action::Discover) {
        QEventLoop loop;
        const auto discovery = Clock::now();
        QObject::connect(&scanner, &Interface::availableDevices, &loop,
                         [&](const QList<KSaneCore::DeviceInformation*>& devices) {
                             std::cout << "discover_ms=" << elapsedMs(discovery)
                                       << " devices=" << devices.size() << '\n';
                             loop.quit();
                         });
        require(scanner.reloadDevicesList(Interface::AllDevices), "discovery could not start");
        loop.exec();
        return 0;
    }

    const QString name = QString::fromLatin1(request.device);
    const int sessions = request.action == Action::Options ? 2 : 1;
    for (int session = 0; session < sessions; ++session) {
        const auto opening = Clock::now();
        const auto status = scanner.openDevice(name);
        std::cout << "open_and_load_ms=" << elapsedMs(opening) << " open_status=" << status << '\n';
        if (request.action == Action::OpenError) {
            require(status != Interface::OpeningSucceeded, "invalid device opened");
            break;
        }
        require(status == Interface::OpeningSucceeded, "openDevice failed");
        if (request.action == Action::Options) {
            options(scanner);
            std::cout << "ready_ms=" << elapsedMs(opening) << '\n';
        } else {
            scan(scanner, request.action);
        }
        scanner.closeDevice();
        QCoreApplication::processEvents();
    }
    return 0;
}

} // namespace
} // namespace NanoScanStudio

int main(int argc, char** argv)
{
    std::cout << std::unitbuf;
    QCoreApplication app(argc, argv);
    QLoggingCategory::setFilterRules(QStringLiteral("*.debug=false"));
    try {
        return NanoScanStudio::run(NanoScanStudio::request(argc, argv));
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}

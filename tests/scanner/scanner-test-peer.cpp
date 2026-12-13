// SPDX-License-Identifier: GPL-3.0-or-later
#include "controlprotocol.h"
#include "activejobstore.h"
#include "deviceprotocol.h"

#include <QCoreApplication>
#include <QJsonArray>
#include <QProcess>
#include <QtEndian>

#include <cstdio>
#include <optional>
#include <signal.h>
#include <string_view>
#include <unistd.h>

using namespace NanoScanStudio::Control;
using namespace Qt::StringLiterals;

namespace {

std::optional<Message> readMessage()
{
    QByteArray header(HeaderSize, Qt::Uninitialized);
    if (std::fread(header.data(), 1, header.size(), stdin) != HeaderSize)
        return std::nullopt;
    const auto length = qFromBigEndian<quint32>(header.constData());
    if (length == 0 || length > MaxPayloadSize)
        return std::nullopt;
    QByteArray body(length, Qt::Uninitialized);
    if (std::fread(body.data(), 1, length, stdin) != length)
        return std::nullopt;
    std::optional<Message> result;
    Decoder decoder;
    decoder.feed(header + body, [&result](const auto &message) {
        result = message;
        return true;
    });
    return result;
}

void send(QByteArrayView bytes)
{
    std::fwrite(bytes.data(), 1, bytes.size(), stdout);
    std::fflush(stdout);
}

void block()
{
    ::signal(SIGTERM, SIG_IGN);
    for (;;)
        ::pause();
}

int runOwner(int argc, char **argv)
{
    QCoreApplication application(argc, argv);
    QProcess worker;
    worker.setStandardInputFile(QString::fromLocal8Bit(argv[3]));
    worker.setStandardErrorFile(QProcess::nullDevice());
    Decoder decoder;
    QObject::connect(&worker, &QProcess::readyReadStandardOutput, &application, [&] {
        const auto bytes = worker.readAllStandardOutput();
        decoder.feed(bytes, [&](const auto &message) {
            if (message.type != Type::Ready)
                return false;
            std::fprintf(stdout, "%lld\n", static_cast<long long>(worker.processId()));
            std::fflush(stdout);
            return true;
        });
    });
    QObject::connect(&worker, &QProcess::finished, &application, &QCoreApplication::quit);
    worker.start(QString::fromLocal8Bit(argv[2]), {"--parent-pid="_L1 + QString::number(::getpid())});
    return application.exec();
}

int runCapturePeer(std::string_view scenario)
{
    namespace Capture = NanoScanStudio::Capture;
    namespace Device = NanoScanStudio::Device;
    using namespace Capture;
    const auto open = readMessage();
    if (!open || open->type != Type::OpenDevice)
        return 2;
    QJsonObject option{{"index"_L1, 0}, {"constraint"_L1, QJsonObject{{"code"_L1, 0}, {"kind"_L1, "none"_L1}}}};
    for (const auto name : {"name"_L1, "title"_L1, "description"_L1, "type"_L1, "unit"_L1})
        option.insert(name, "fixture"_L1);
    for (const auto name : {"size"_L1, "capabilities"_L1, "type-code"_L1, "unit-code"_L1})
        option.insert(name, 0);
    for (const auto name : {"active"_L1, "readable"_L1, "writable"_L1, "automatic"_L1})
        option.insert(name, false);
    const auto reply = Device::encodeReply({Device::Error::None, {}, true,
        {{"generation"_L1, 1}, {"parameter-revision"_L1, 0}, {"options"_L1, QJsonArray{option}}}});
    send(encode({Type::DeviceOpened, open->session, open->request}));
    send(encode({Type::DevicePart, open->session, open->request, Device::part(reply, 0)}));
    send(encode({Type::DeviceDone, open->session, open->request}));

    const auto request = readMessage();
    if (!request || request->type != Type::Capture)
        return 2;
    auto target = decodeTarget(request->data);
    if (!target)
        return 2;
    std::unique_ptr<Writer> writer;
    if (scenario != "capture-missing") {
        Problem problem;
        writer = Writer::open(*target, problem);
        const int length = scenario == "capture-truncated" ? 15 : scenario == "capture-oversized" ? 17 : 16;
        if (!writer || writer->append(QByteArray(length, '\0')).error != Error::None)
            return 2;
        if (scenario != "capture-writer-active") {
            if (writer->finish(length).error != Error::None)
                return 2;
            writer.reset();
        }
    }
    if (scenario == "capture-no-completion") {
        send(encode({Type::CaptureProgress, request->session, request->request, encodeProgress({16, 16})}));
        return 0;
    }
    if (scenario == "capture-foreign")
        target->image = QString(32, target->image.front() == u'a' ? u'b' : u'a');
    const Image image{ByteOrder::Unspecified, {},
                      {{Format::Gray, 8, 8, scenario == "capture-invalid-layout" ? 7 : 8, 2, true, 16}}, 16};
    std::optional<Message> cancel;
    if (scenario == "capture-late-success") {
        cancel = readMessage();
        if (!cancel || cancel->type != Type::CancelCapture
            || cancel->data.value("capture-request"_L1).toInteger() != request->request)
            return 2;
    }
    send(encode({Type::PageComplete, request->session,
                 request->request - (scenario == "capture-stale" ? 1 : 0),
                 {{"target"_L1, encodeTarget(*target)}, {"image"_L1, encodeImage(image)}}}));
    if (cancel)
        send(encode({Type::CaptureCancelled, cancel->session, cancel->request, {{"connected"_L1, true}}}));
    const auto shutdown = readMessage();
    if (!shutdown || shutdown->type != Type::Shutdown)
        return 2;
    writer.reset();
    send(encode({Type::Stopped, shutdown->session, shutdown->request}));
    return 0;
}

} // namespace

int main(int argc, char **argv)
{
    if (argc < 2)
        return 2;
    const std::string_view scenario = argv[1];
    if (scenario == "owner")
        return argc == 4 ? runOwner(argc, argv) : 2;
    if (scenario == "stall-handshake")
        block();
    const auto hello = readMessage();
    if (!hello || hello->type != Type::Hello)
        return 2;
    if (scenario == "wait-for-eof")
        return readMessage() ? 2 : 0;
    if (scenario == "oversized") {
        QByteArray header(HeaderSize, Qt::Uninitialized);
        qToBigEndian(quint32(MaxPayloadSize + 1), header.data());
        send(header);
        return 0;
    }
    if (scenario == "early-pong") {
        send(encode({Type::Pong, hello->session, 1}));
        return 0;
    }
    auto ready = encode({Type::Ready, hello->session, 1});
    if (scenario == "wrong-version") {
        send(ready.replace(R"("version":1)", R"("version":2)"));
        return 0;
    }
    if (scenario == "invalid-json") {
        ready[HeaderSize] = '[';
        send(ready);
        return 0;
    }
    if (scenario == "closed-mid-frame") {
        send(QByteArrayView(ready).first(HeaderSize + 8));
        return 0;
    }
    if (scenario == "fragmented") {
        send(QByteArrayView(ready).first(2));
        ::usleep(15000);
        send(QByteArrayView(ready).sliced(2, 5));
        ::usleep(15000);
        send(QByteArrayView(ready).sliced(7));
    } else {
        send(ready);
    }
    if (scenario == "blocked") {
        block();
        return 2;
    }
    if (scenario == "shutdown-no-ack") {
        const auto shutdown = readMessage();
        return (shutdown && shutdown->type == Type::Shutdown) ? 0 : 2;
    }
    if (scenario.starts_with("capture-"))
        return runCapturePeer(scenario);
    const auto ping = readMessage();
    if (!ping || ping->type != Type::Ping)
        return 2;
    if (scenario == "crash")
        ::raise(SIGKILL);
    if (scenario == "stale-request") {
        send(encode({Type::Pong, ping->session, ping->request - 1}));
        return 0;
    }
    if (scenario == "stale-session") {
        auto stale = ping->session;
        stale[0] = stale.at(0) == u'0' ? u'1' : u'0';
        send(encode({Type::Pong, stale, ping->request}));
        return 0;
    }
    if (scenario == "out-of-order") {
        const auto second = readMessage();
        if (!second)
            return 2;
        send(encode({Type::Pong, second->session, second->request}));
        return 0;
    }
    if (scenario == "closed-output-running") {
        const auto pong = encode({Type::Pong, ping->session, ping->request});
        send(QByteArrayView(pong).first(HeaderSize + 8));
        ::close(STDOUT_FILENO);
        block();
    }
    send(encode({Type::Pong, ping->session, ping->request}));
    const auto shutdown = readMessage();
    if (!shutdown || shutdown->type != Type::Shutdown)
        return 2;
    send(encode({Type::Stopped, shutdown->session, shutdown->request}));
    return 0;
}

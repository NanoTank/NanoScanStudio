// SPDX-License-Identifier: GPL-3.0-or-later
#include "controlprotocol.h"

#include <QCoreApplication>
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

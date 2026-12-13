// SPDX-License-Identifier: GPL-3.0-or-later
#include "probe.h"

#include <QCoreApplication>
#include <QFile>
#include <QLocalSocket>

#include <csignal>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace NanoScanStudio {
namespace {

bool writeAll(QIODevice& device, const char* data, qint64 bytes)
{
    while (bytes > 0) {
        const auto written = device.write(data, bytes);
        if (written <= 0) {
            return false;
        }
        data += written;
        bytes -= written;
    }
    return true;
}

bool send(QFile& output, const QByteArray& line)
{
    return writeAll(output, line.constData(), line.size());
}

bool expect(QFile& input, const QByteArray& line)
{
    std::array<char, LineLimit + 1> buffer{};
    const auto count = input.readLine(buffer.data(), buffer.size());
    return count == line.size() && QByteArrayView(buffer.data(), count) == QByteArrayView(line);
}

int transfer(const QString& mode, qint64 bytes, const QString& endpoint, QFile& input, QFile& output)
{
    QFile file(endpoint);
    QLocalSocket socket;
    QIODevice* target = &output;
    if (mode == QStringLiteral("file") || mode == QStringLiteral("file-short")) {
        if (!file.open(QIODevice::WriteOnly | QIODevice::NewOnly | QIODevice::Unbuffered)) {
            return 2;
        }
        target = &file;
    } else if (mode == QStringLiteral("socket")) {
        socket.connectToServer(endpoint, QIODevice::WriteOnly);
        if (socket.state() != QLocalSocket::ConnectedState && !socket.waitForConnected(3000)) {
            return 2;
        }
        target = &socket;
    }

    auto block = makeBlock();
    for (qint64 offset = 0; offset < bytes; offset += BlockBytes) {
        stamp(block, offset);
        const bool crash = mode == QStringLiteral("crash") && offset == BlockBytes;
        if (!writeAll(*target, block.data(), crash ? BlockBytes / 2 : BlockBytes)) {
            return 2;
        }
        if (crash) {
            std::raise(SIGABRT);
            return 2;
        }
        if (target == &file) {
            const auto sent = offset + BlockBytes;
            if (sent % FileProgressBytes == 0
                && !send(output, "BYTES " + QByteArray::number(sent) + '\n')) {
                return 2;
            }
        } else {
            while (target == &socket && socket.bytesToWrite() > 0) {
                if (!socket.waitForBytesWritten(3000) && socket.bytesToWrite() > 0) {
                    return 2;
                }
            }
            if (!expect(input, "NEXT\n")) {
                return 2;
            }
        }
    }
    if (target == &file) {
        if (!file.flush()) {
            return 2;
        }
        file.close();
    }
    return send(output, "DONE " + QByteArray::number(peakKiB()) + '\n') ? 0 : 2;
}

int run(const QStringList& arguments)
{
    if (arguments.size() != 5) {
        return 2;
    }
    const auto mode = arguments.at(1);
    bool sizeOk = false;
    const auto bytes = arguments.at(2).toLongLong(&sizeOk);
    const auto parent = arguments.at(4).toLongLong();
    if (!sizeOk || bytes < 0 || bytes > 256 * MiB || bytes % BlockBytes != 0
        || parent <= 1 || prctl(PR_SET_PDEATHSIG, SIGKILL) != 0 || getppid() != parent
        || prctl(PR_SET_DUMPABLE, 0) != 0) {
        return 2;
    }
    umask(0077);
    QFile input;
    QFile output;
    if (!input.open(STDIN_FILENO, QIODevice::ReadOnly | QIODevice::Unbuffered)
        || !output.open(STDOUT_FILENO, QIODevice::WriteOnly | QIODevice::Unbuffered)
        || !send(output, "READY 1\n") || !expect(input, "GO\n")) {
        return 2;
    }
    if (mode == QStringLiteral("block")) {
        if (std::signal(SIGTERM, SIG_IGN) == SIG_ERR || !send(output, "BLOCKED\n")) {
            return 2;
        }
        for (;;) {
            pause();
        }
    }
    if (mode == QStringLiteral("cancel")) {
        return send(output, "WAIT\n") && expect(input, "CANCEL\n") && send(output, "CANCELLED\n")
            ? 0 : 2;
    }
    if (mode != QStringLiteral("pipe") && mode != QStringLiteral("socket")
        && mode != QStringLiteral("file") && mode != QStringLiteral("file-short")
        && mode != QStringLiteral("crash")) {
        return 2;
    }
    return transfer(mode, mode == QStringLiteral("file-short") ? BlockBytes : bytes,
                    arguments.at(3), input, output);
}

} // namespace
} // namespace NanoScanStudio

int main(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
    return NanoScanStudio::run(app.arguments());
}

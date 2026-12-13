// SPDX-License-Identifier: GPL-3.0-or-later
#include "controlprotocol.h"

#include <QtEndian>
#include <QtTest>

using namespace NanoScanStudio::Control;
using namespace Qt::StringLiterals;

namespace {

QByteArray header(quint32 length)
{
    QByteArray result(HeaderSize, Qt::Uninitialized);
    qToBigEndian(length, result.data());
    return result;
}

QByteArray frame(QByteArrayView body)
{
    return header(static_cast<quint32>(body.size())).append(body);
}

const QString Session = u"0123456789abcdef0123456789abcdef"_s;
const QByteArray Hello =
    R"({"type":"hello","version":1,"session":"0123456789abcdef0123456789abcdef","request":1})";

} // namespace

class TestControlProtocol : public QObject
{
    Q_OBJECT

private slots:
    void fragmentedAndCoalescedFrames()
    {
        Decoder decoder;
        const auto hello = encode({Type::Hello, Session, 1});
        const auto ping = encode({Type::Ping, Session, 2});
        const auto shutdown = encode({Type::Shutdown, Session, 3});
        QCOMPARE(qFromBigEndian<quint32>(hello.constData()), quint32(hello.size() - HeaderSize));
        QList<Message> received;
        const auto receive = [&received](const Message &message) {
            received.append(message);
            return true;
        };
        for (qsizetype offset = 0; offset < hello.size() - 1; ++offset) {
            QCOMPARE(decoder.feed(QByteArrayView(hello).sliced(offset, 1), receive), DecodeError::None);
            QVERIFY(decoder.hasPartialFrame());
        }
        QCOMPARE(received.size(), 0);
        QCOMPARE(decoder.feed(hello.last(1) + ping + shutdown.first(3), receive), DecodeError::None);
        QVERIFY(decoder.hasPartialFrame());
        QCOMPARE(decoder.feed(shutdown.sliced(3), receive), DecodeError::None);
        QVERIFY(!decoder.hasPartialFrame());
        QCOMPARE(received.size(), 3);
        QCOMPARE(received.at(0).type, Type::Hello);
        QCOMPARE(received.at(0).session, Session);
        QCOMPARE(received.at(1).type, Type::Ping);
        QCOMPARE(received.at(2).request, 3);
    }

    void payloadSizeAndStoppedConsumer()
    {
        QByteArray payload = Hello;
        payload.resize(MaxPayloadSize, ' ');
        Decoder decoder;
        int received = 0;
        const auto accept = [&received](const Message &) { return ++received == 1; };
        QCOMPARE(decoder.feed(frame(payload) + frame(Hello) + frame(Hello), accept),
                 DecodeError::UnexpectedMessage);
        QCOMPARE(received, 2);

        for (const quint32 length : {0U, quint32(MaxPayloadSize + 1), 0xffffffffU}) {
            Decoder oversized;
            QCOMPARE(oversized.feed(header(length), accept), DecodeError::InvalidLength);
        }
        QCOMPARE(received, 2);
    }

    void deviceEnvelope()
    {
        Decoder decoder;
        const QJsonObject data{{"id"_L1, "test:0"_L1}};
        const auto bytes = encode({Type::OpenDevice, Session, 2, data});
        QCOMPARE(decoder.feed(bytes, [&data](const Message &message) {
            return message.type == Type::OpenDevice && message.data == data;
        }), DecodeError::None);
        QByteArray duplicate = bytes.sliced(HeaderSize);
        duplicate.replace(R"("id":"test:0")", R"("id":"discarded","id":"test:0")");
        QCOMPARE(decoder.feed(frame(duplicate), [](const Message &) { return true; }),
                 DecodeError::InvalidMessage);
        QVERIFY(encode({Type::Ping, Session, 3, data}).isEmpty());
    }

    void invalidEnvelope_data()
    {
        QTest::addColumn<QByteArray>("body");
        QTest::addColumn<DecodeError>("error");
        const auto malformed = DecodeError::InvalidMessage;
        QTest::newRow("non-object") << QByteArray("[]") << malformed;
        QTest::newRow("invalid-json") << QByteArray("{this is not json}") << malformed;
        QTest::newRow("invalid-utf8") << QByteArray(Hello).insert(9, char(0xff)) << malformed;
        QTest::newRow("unsupported-version") << QByteArray(Hello).replace(":1,", ":2,")
                                              << DecodeError::UnsupportedVersion;
        QTest::newRow("unknown-type") << QByteArray(Hello).replace("hello", "other") << malformed;
        QTest::newRow("extra-data") << QByteArray(Hello).insert(1, R"("blob":"test",)") << malformed;
        QTest::newRow("duplicate-field") << QByteArray(Hello).insert(1, R"("request":9,)") << malformed;
        QTest::newRow("missing-id") << QByteArray(Hello).replace(R"(,"request":1)", "") << malformed;
        QTest::newRow("bad-session") << QByteArray(Hello).replace("abcdef", "qwerty") << malformed;
        QTest::newRow("zero-id") << QByteArray(Hello).replace(":1}", ":0}") << malformed;
        QTest::newRow("fractional-id") << QByteArray(Hello).replace(":1}", ":1.3}") << malformed;
        QTest::newRow("oversized-id") << QByteArray(Hello).replace(":1}", ":4294967296}") << malformed;
        QTest::newRow("string-id") << QByteArray(Hello).replace(":1}", R"(:"1"})") << malformed;
    }

    void invalidEnvelope()
    {
        QFETCH(QByteArray, body);
        QFETCH(DecodeError, error);
        Decoder decoder;
        bool delivered = false;
        QCOMPARE(decoder.feed(frame(body), [&delivered](const Message &) { return delivered = true; }), error);
        QVERIFY(!delivered);
    }
};

QTEST_APPLESS_MAIN(TestControlProtocol)
#include "test-control-protocol.moc"

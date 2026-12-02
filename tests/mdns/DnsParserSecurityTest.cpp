#include <QtEndian>
#include <QtTest/QtTest>

#include <qmdnsengine/dns.h>
#include <qmdnsengine/message.h>
#include <qmdnsengine/query.h>

namespace
{

void appendInteger(QByteArray &packet, quint16 value)
{
    const quint16 encoded = qToBigEndian<quint16>(value);
    packet.append(reinterpret_cast<const char *>(&encoded), sizeof(encoded));
}

QByteArray questionPacket(quint16 questionCount)
{
    QByteArray packet;
    appendInteger(packet, 0);  // transaction ID
    appendInteger(packet, 0);  // flags
    appendInteger(packet, questionCount);
    appendInteger(packet, 0);  // answers
    appendInteger(packet, 0);  // authority records
    appendInteger(packet, 0);  // additional records
    return packet;
}

void appendQuestionFields(QByteArray &packet)
{
    appendInteger(packet, QMdnsEngine::PTR);
    appendInteger(packet, 1);
}

void appendPointer(QByteArray &packet, quint16 offset)
{
    appendInteger(packet, static_cast<quint16>(0xc000 | offset));
}

void appendLongName(QByteArray &packet, int finalLabelLength)
{
    const int labelLengths[] = {63, 63, 63, finalLabelLength};
    for (int labelLength : labelLengths) {
        packet.append(static_cast<char>(labelLength));
        packet.append(QByteArray(labelLength, 'a'));
    }
    packet.append('\0');
}

QByteArray repeatedMaximumNamePacket(quint16 questionCount)
{
    QByteArray packet = questionPacket(questionCount);
    appendLongName(packet, 61);  // 255 octets in expanded DNS wire format
    appendQuestionFields(packet);
    for (quint16 i = 1; i < questionCount; ++i) {
        appendPointer(packet, 12);
        appendQuestionFields(packet);
    }
    return packet;
}

}

class DnsParserSecurityTest : public QObject
{
    Q_OBJECT

private slots:
    void ordinaryQueryRoundTrips()
    {
        QMdnsEngine::Query query;
        query.setName("_airplay._tcp.local.");
        query.setType(QMdnsEngine::PTR);
        QMdnsEngine::Message outgoing;
        outgoing.addQuery(query);

        QByteArray packet;
        QMdnsEngine::toPacket(outgoing, packet);
        QMdnsEngine::Message parsed;

        QVERIFY(QMdnsEngine::fromPacket(packet, parsed));
        QCOMPARE(parsed.queries().size(), 1);
        QCOMPARE(parsed.queries().first().name(), query.name());
        QCOMPARE(parsed.queries().first().type(), query.type());
    }

    void compressedNamesWithinBudgetAreAccepted()
    {
        const QByteArray packet = repeatedMaximumNamePacket(16);
        QMdnsEngine::Message parsed;

        QVERIFY(QMdnsEngine::fromPacket(packet, parsed));
        QCOMPARE(parsed.queries().size(), 16);
        QCOMPARE(parsed.queries().first().name(), parsed.queries().last().name());
    }

    void nameBeyondProtocolLimitIsRejected()
    {
        QByteArray packet = questionPacket(1);
        appendLongName(packet, 62);  // 256 octets in expanded DNS wire format
        appendQuestionFields(packet);
        QMdnsEngine::Message parsed;

        QVERIFY(!QMdnsEngine::fromPacket(packet, parsed));
    }

    void repeatedCompressedNamesExhaustBudget()
    {
        const QByteArray packet = repeatedMaximumNamePacket(300);
        QMdnsEngine::Message parsed;

        QVERIFY(!QMdnsEngine::fromPacket(packet, parsed));
    }

    void excessivePointerChainIsRejected()
    {
        QByteArray packet = questionPacket(257);
        quint16 previousNameOffset = 12;
        packet.append('\0');
        appendQuestionFields(packet);
        for (int i = 1; i < 257; ++i) {
            const quint16 nameOffset = static_cast<quint16>(packet.length());
            appendPointer(packet, previousNameOffset);
            appendQuestionFields(packet);
            previousNameOffset = nameOffset;
        }
        QMdnsEngine::Message parsed;

        QVERIFY(!QMdnsEngine::fromPacket(packet, parsed));
    }

    void excessiveQuestionCountIsRejected()
    {
        QByteArray packet = questionPacket(4097);
        for (int i = 0; i < 4097; ++i) {
            packet.append('\0');
            appendQuestionFields(packet);
        }
        QMdnsEngine::Message parsed;

        QVERIFY(!QMdnsEngine::fromPacket(packet, parsed));
    }
};

QTEST_GUILESS_MAIN(DnsParserSecurityTest)
#include "DnsParserSecurityTest.moc"

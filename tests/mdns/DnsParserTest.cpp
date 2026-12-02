#include <qmdnsengine/dns.h>
#include <qmdnsengine/message.h>
#include <qmdnsengine/record.h>

#include <QHostAddress>

#include <cstdio>
#include <cstdlib>

static void require(bool value, const char *reason)
{
    if (!value) {
        std::fprintf(stderr, "FAIL: %s\n", reason);
        std::exit(1);
    }
}

static void append16(QByteArray &packet, quint16 value)
{
    packet.append(static_cast<char>(value >> 8));
    packet.append(static_cast<char>(value));
}

static void append32(QByteArray &packet, quint32 value)
{
    packet.append(static_cast<char>(value >> 24));
    packet.append(static_cast<char>(value >> 16));
    packet.append(static_cast<char>(value >> 8));
    packet.append(static_cast<char>(value));
}

static QByteArray header(quint16 answers)
{
    QByteArray packet;
    append16(packet, 0); // transaction ID
    append16(packet, 0); // flags
    append16(packet, 0); // questions
    append16(packet, answers);
    append16(packet, 0); // authority records
    append16(packet, 0); // additional records
    return packet;
}

static void appendRecord(QByteArray &packet, quint16 type, quint16 dataLen,
                         const QByteArray &rdata = {})
{
    packet.append('\0'); // root name
    append16(packet, type);
    append16(packet, 1); // Internet class
    append32(packet, 120);
    append16(packet, dataLen);
    packet.append(rdata);
}

static void rejectsWrappedUnknownRecord()
{
    QByteArray packet = header(0xffff);
    appendRecord(packet, 99, 65525);
    require(packet.size() == 23, "rewind construction remains a 23-byte packet");

    QMdnsEngine::Message message;
    require(!QMdnsEngine::fromPacket(packet, message), "wrapped unknown RDLENGTH must be rejected");
    require(message.records().isEmpty(), "rejected record count must not append records");
}

static void rejectsTruncatedUnknownRecord()
{
    QByteArray packet = header(1);
    appendRecord(packet, 99, 4, QByteArray::fromHex("aabbcc"));

    QMdnsEngine::Message message;
    require(!QMdnsEngine::fromPacket(packet, message), "truncated unknown RDATA must be rejected");
    require(message.records().isEmpty(), "truncated unknown record must not be appended");
}

static void rejectsKnownLengthMismatch()
{
    QByteArray packet = header(1);
    appendRecord(packet, QMdnsEngine::A, 5, QByteArray::fromHex("c000020100"));

    QMdnsEngine::Message message;
    require(!QMdnsEngine::fromPacket(packet, message), "A record with mismatched RDLENGTH must be rejected");
    require(message.records().isEmpty(), "mismatched known record must not be appended");
}

static void preservesValidUnknownRecordSkipping()
{
    QByteArray packet = header(2);
    appendRecord(packet, 99, 3, QByteArray::fromHex("aabbcc"));
    appendRecord(packet, QMdnsEngine::A, 4, QByteArray::fromHex("c0000201"));

    QMdnsEngine::Message message;
    require(QMdnsEngine::fromPacket(packet, message), "bounded unknown RDATA must remain accepted");
    const auto records = message.records();
    require(records.size() == 2, "valid records after unknown RDATA must remain aligned");
    require(records.at(0).type() == 99, "unknown record type must be retained");
    require(records.at(1).address() == QHostAddress("192.0.2.1"),
            "known record after unknown RDATA must decode normally");
}

static void preservesCompressedPtrTargetBeforeRdata()
{
    const QByteArray serviceName = "Living Room._airplay._tcp.local.";
    QMdnsEngine::Record srv;
    srv.setName(serviceName);
    srv.setType(QMdnsEngine::SRV);
    srv.setTarget("receiver.local.");
    srv.setPort(7000);

    QMdnsEngine::Record ptr;
    ptr.setName("_airplay._tcp.local.");
    ptr.setType(QMdnsEngine::PTR);
    ptr.setTarget(serviceName);

    QMdnsEngine::Message response;
    response.setResponse(true);
    response.addRecord(srv);
    response.addRecord(ptr);

    QByteArray packet;
    QMdnsEngine::toPacket(response, packet);
    require(packet.endsWith(QByteArray::fromHex("0002c00c")),
            "PTR RDATA must contain a pointer to the first record name");

    QMdnsEngine::Message parsed;
    require(QMdnsEngine::fromPacket(packet, parsed), "compressed PTR record must remain accepted");
    const auto records = parsed.records();
    require(records.size() == 2, "both records must be decoded");
    require(records.at(1).target() == serviceName, "PTR target must resolve before its RDATA");
}

int main()
{
    rejectsWrappedUnknownRecord();
    rejectsTruncatedUnknownRecord();
    rejectsKnownLengthMismatch();
    preservesValidUnknownRecordSkipping();
    preservesCompressedPtrTargetBeforeRdata();
    return 0;
}

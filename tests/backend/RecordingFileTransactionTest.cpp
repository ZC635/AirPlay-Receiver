#include <QtTest/QtTest>

#include "backend/RecordingFileTransaction.h"
#include "platform/FileSystemPath.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QTextStream>

#include <string>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <aclapi.h>
#endif

namespace {

const QDateTime kLocalNow(QDate(2026, 7, 13), QTime(9, 8, 7));
const QUuid kUuid(QStringLiteral("01234567-89ab-cdef-0123-456789abcdef"));
const QString kId = QStringLiteral("0123456789abcdef0123456789abcdef");

QString lockPath(const QString &directory, const QString &id = kId) {
    return QDir(directory).filePath(QStringLiteral(".airplay-recording-%1.lock").arg(id));
}

QStringList temporaryPaths(const QString &directory, const QString &id) {
    return {
        QDir(directory).filePath(QStringLiteral(".airplay-recording-%1.video.mkv.part").arg(id)),
        QDir(directory).filePath(QStringLiteral(".airplay-recording-%1.mp4.part").arg(id)),
    };
}

void writeBytes(const QString &path, const QByteArray &bytes) {
    QFile file(path);
    QVERIFY2(file.open(QIODevice::WriteOnly | QIODevice::Truncate), qPrintable(file.errorString()));
    QCOMPARE(file.write(bytes), bytes.size());
    file.close();
}

QByteArray readBytes(const QString &path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return {};
    return file.readAll();
}

RecordingFileReservation reserveOrFail(const QString &directory, const QUuid &uuid = kUuid) {
    const RecordingFileReservationResult result =
        RecordingFileTransaction::reserve(directory, kLocalNow, uuid);
    if (!result.reservation.has_value()) {
        QTest::qFail(qPrintable(result.error), __FILE__, __LINE__);
        return {};
    }
    return *result.reservation;
}

#ifdef Q_OS_WIN
RecordingFileReservation publicationFixture(const QTemporaryDir &source,
                                             const QString &output) {
    const QStringList paths = temporaryPaths(source.path(), kId);
    return {paths.first(), source.filePath(QStringLiteral("unused-audio.part")),
            paths.last(), QDir(output).filePath(QStringLiteral("AirPlay Recording.mp4")), {}};
}

struct DaclSnapshot {
    QByteArray bytes;
    bool protectedDacl = false;
    bool inheritedReader = false;
};

DaclSnapshot readDacl(const QString &path, PSID reader) {
    auto native = FileSystemPath::forIo(path).toStdWString();
    PSECURITY_DESCRIPTOR descriptor = nullptr;
    PACL dacl = nullptr;
    if (GetNamedSecurityInfoW(native.data(), SE_FILE_OBJECT, DACL_SECURITY_INFORMATION,
                             nullptr, nullptr, &dacl, nullptr, &descriptor) != ERROR_SUCCESS) {
        return {};
    }
    const auto freeDescriptor = qScopeGuard([&] { LocalFree(descriptor); });
    ACL_SIZE_INFORMATION size{};
    SECURITY_DESCRIPTOR_CONTROL control = 0;
    DWORD revision = 0;
    if (!dacl || !GetAclInformation(dacl, &size, sizeof(size), AclSizeInformation) ||
        !GetSecurityDescriptorControl(descriptor, &control, &revision)) {
        return {};
    }
    bool inheritedReader = false;
    for (DWORD index = 0; index < size.AceCount; ++index) {
        void *entry = nullptr;
        if (!GetAce(dacl, index, &entry)) return {};
        auto *ace = static_cast<ACCESS_ALLOWED_ACE *>(entry);
        if (ace->Header.AceType == ACCESS_ALLOWED_ACE_TYPE &&
            (ace->Header.AceFlags & INHERITED_ACE) && (ace->Mask & FILE_READ_DATA) &&
            EqualSid(reader, &ace->SidStart)) {
            inheritedReader = true;
        }
    }
    return {QByteArray(reinterpret_cast<const char *>(dacl), size.AclBytesInUse),
            (control & SE_DACL_PROTECTED) != 0, inheritedReader};
}

quint64 recordingFileIndex(const QString &path) {
    const auto native = FileSystemPath::forIo(path).toStdWString();
    const HANDLE file = CreateFileW(native.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ,
                                   nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (file == INVALID_HANDLE_VALUE) return 0;
    const auto closeFile = qScopeGuard([&] { CloseHandle(file); });
    BY_HANDLE_FILE_INFORMATION info{};
    if (!GetFileInformationByHandle(file, &info)) return 0;
    return (quint64(info.nFileIndexHigh) << 32) | info.nFileIndexLow;
}

class DirectoryAccessDeny {
public:
    DirectoryAccessDeny(const QString &path, DWORD permissions, DWORD inheritance)
        : m_path(QDir::toNativeSeparators(path).toStdWString()) {
        const DWORD query = GetNamedSecurityInfoW(
            m_path.data(), SE_FILE_OBJECT, DACL_SECURITY_INFORMATION,
            nullptr, nullptr, &m_originalDacl, nullptr, &m_descriptor);
        if (query != ERROR_SUCCESS) {
            m_error = QStringLiteral("GetNamedSecurityInfoW failed: %1").arg(query);
            return;
        }
        SECURITY_DESCRIPTOR_CONTROL control = 0;
        DWORD revision = 0;
        if (!GetSecurityDescriptorControl(m_descriptor, &control, &revision)) {
            m_error = QStringLiteral("GetSecurityDescriptorControl failed: %1").arg(GetLastError());
            return;
        }
        m_wasProtected = (control & SE_DACL_PROTECTED) != 0;

        SID_IDENTIFIER_AUTHORITY worldAuthority = SECURITY_WORLD_SID_AUTHORITY;
        if (!AllocateAndInitializeSid(&worldAuthority, 1, SECURITY_WORLD_RID,
                                     0, 0, 0, 0, 0, 0, 0, &m_worldSid)) {
            m_error = QStringLiteral("AllocateAndInitializeSid failed: %1").arg(GetLastError());
            return;
        }
        EXPLICIT_ACCESSW deny{};
        deny.grfAccessPermissions = permissions;
        deny.grfAccessMode = DENY_ACCESS;
        deny.grfInheritance = inheritance;
        deny.Trustee.TrusteeForm = TRUSTEE_IS_SID;
        deny.Trustee.TrusteeType = TRUSTEE_IS_WELL_KNOWN_GROUP;
        deny.Trustee.ptstrName = static_cast<LPWSTR>(m_worldSid);
        const DWORD aclResult = SetEntriesInAclW(1, &deny, m_originalDacl, &m_deniedDacl);
        if (aclResult != ERROR_SUCCESS) {
            m_error = QStringLiteral("SetEntriesInAclW failed: %1").arg(aclResult);
            return;
        }
        const DWORD setResult = SetNamedSecurityInfoW(
            m_path.data(), SE_FILE_OBJECT,
            DACL_SECURITY_INFORMATION | PROTECTED_DACL_SECURITY_INFORMATION,
            nullptr, nullptr, m_deniedDacl, nullptr);
        if (setResult != ERROR_SUCCESS) {
            m_error = QStringLiteral("SetNamedSecurityInfoW deny failed: %1").arg(setResult);
            return;
        }
        m_active = true;
    }

    ~DirectoryAccessDeny() {
        restore();
        if (m_deniedDacl) LocalFree(m_deniedDacl);
        if (m_worldSid) FreeSid(m_worldSid);
        if (m_descriptor) LocalFree(m_descriptor);
    }

    bool active() const { return m_active; }
    QString error() const { return m_error; }

    void restore() {
        if (!m_active) return;
        const SECURITY_INFORMATION protection =
            m_wasProtected ? PROTECTED_DACL_SECURITY_INFORMATION : UNPROTECTED_DACL_SECURITY_INFORMATION;
        SetNamedSecurityInfoW(m_path.data(), SE_FILE_OBJECT,
                              DACL_SECURITY_INFORMATION | protection,
                              nullptr, nullptr, m_originalDacl, nullptr);
        m_active = false;
    }

private:
    std::wstring m_path;
    PSECURITY_DESCRIPTOR m_descriptor = nullptr;
    PACL m_originalDacl = nullptr;
    PACL m_deniedDacl = nullptr;
    PSID m_worldSid = nullptr;
    bool m_wasProtected = false;
    bool m_active = false;
    QString m_error;
};
#endif

} // namespace

class RecordingFileTransactionTest : public QObject {
    Q_OBJECT

private slots:
#ifdef Q_OS_WIN
    void rejectedNamespacesCannotCleanupCurrentDirectory_data() {
        QTest::addColumn<QString>("directory");
        QTest::newRow("device") << QStringLiteral("\\\\.\\pipe\\airplay");
        QTest::newRow("extended-device") << QStringLiteral("\\\\?\\GLOBALROOT\\Device\\test");
    }

    void rejectedNamespacesCannotCleanupCurrentDirectory() {
        QFETCH(QString, directory);
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QStringList ownedNames = temporaryPaths(root.path(), kId);
        for (const QString &path : ownedNames) writeBytes(path, "CURRENT-DIRECTORY-MUST-STAY");
        const QString previous = QDir::currentPath();
        QVERIFY(QDir::setCurrent(root.path()));
        const auto deleted = RecordingFileTransaction::cleanupStaleTemporaryFiles(directory);
        bool preserved = true;
        for (const QString &path : ownedNames) preserved &= readBytes(path) == "CURRENT-DIRECTORY-MUST-STAY";
        const bool noLocks = QDir(root.path()).entryList({QStringLiteral("*.lock"), QStringLiteral("*.rmlock")},
                                                       QDir::Files | QDir::Hidden).isEmpty();
        const bool restored = QDir::setCurrent(previous);
        QVERIFY(restored);
        QVERIFY(deleted.isEmpty());
        QVERIFY(preserved && noLocks);
    }

    void extendedAudioErrorsUseLogicalPath() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const auto reservation = reserveOrFail(root.path());
        QVERIFY(!reservation.audioSpoolPath.isEmpty());
        const QString claimed = RecordingFileTransaction::claimOptionalAudioSpool(reservation.audioSpoolPath);
        const QString extended = QStringLiteral("\\\\?\\") + QDir::toNativeSeparators(reservation.audioSpoolPath);
        const QString repeated = RecordingFileTransaction::claimOptionalAudioSpool(extended);
        RecordingFileTransaction::discard(reservation);
        QVERIFY2(claimed.isEmpty(), qPrintable(claimed));
        QVERIFY(repeated.contains(QStringLiteral("already claimed")));
        QVERIFY(repeated.contains(reservation.audioSpoolPath));
        QVERIFY(!repeated.contains(QStringLiteral("\\\\?\\")));
        QVERIFY(!repeated.contains(QStringLiteral("//?/")));
    }

    void windowsFileSystemPathForms_data() {
        QTest::addColumn<QString>("input");
        QTest::addColumn<QString>("logical");
        QTest::addColumn<QString>("io");
        QTest::newRow("drive-dot-unicode") << QStringLiteral("C:/AirPlay/dir/../视频.mp4")
            << QStringLiteral("C:/AirPlay/视频.mp4") << QStringLiteral("\\\\?\\C:\\AirPlay\\视频.mp4");
        QTest::newRow("unc-dot-unicode") << QStringLiteral("//server/share/dir/../视频.mp4")
            << QStringLiteral("//server/share/视频.mp4") << QStringLiteral("\\\\?\\UNC\\server\\share\\视频.mp4");
        QTest::newRow("extended-drive") << QStringLiteral("\\\\?\\C:\\AirPlay\\视频.mp4")
            << QStringLiteral("C:/AirPlay/视频.mp4") << QStringLiteral("\\\\?\\C:\\AirPlay\\视频.mp4");
        QTest::newRow("extended-unc") << QStringLiteral("\\\\?\\UNC\\server\\share\\视频.mp4")
            << QStringLiteral("//server/share/视频.mp4") << QStringLiteral("\\\\?\\UNC\\server\\share\\视频.mp4");
        QTest::newRow("empty") << QString() << QString() << QString();
        QTest::newRow("device") << QStringLiteral("\\\\.\\pipe\\airplay") << QString() << QString();
        QTest::newRow("extended-device") << QStringLiteral("\\\\?\\GLOBALROOT\\Device\\test") << QString() << QString();
    }

    void windowsFileSystemPathForms() {
        QFETCH(QString, input);
        QFETCH(QString, logical);
        QFETCH(QString, io);
        QCOMPARE(FileSystemPath::absolute(input), logical);
        QCOMPARE(FileSystemPath::forIo(input), io);
    }

    void extendedInputKeepsLogicalReservationAndLockIdentity() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString directory = root.filePath(QStringLiteral("目录"));
        const QString extendedDirectory = QStringLiteral("\\\\?\\") + QDir::toNativeSeparators(directory);
        const auto result = RecordingFileTransaction::reserve(extendedDirectory, kLocalNow, kUuid);
        QVERIFY2(result.reservation.has_value(), qPrintable(result.error));
        const auto reservation = *result.reservation;
        const auto duplicate = RecordingFileTransaction::reserve(directory, kLocalNow, kUuid);
        const QString extendedAudio = QStringLiteral("\\\\?\\") + QDir::toNativeSeparators(reservation.audioSpoolPath);
        const QString audioError = RecordingFileTransaction::claimOptionalAudioSpool(extendedAudio);
        const QString repeatedAudioError = RecordingFileTransaction::claimOptionalAudioSpool(reservation.audioSpoolPath);
        RecordingFileTransaction::discard(reservation);
        QVERIFY(!duplicate.reservation.has_value());
        QVERIFY(duplicate.error.contains(QStringLiteral("already active")));
        QCOMPARE(QFileInfo(reservation.finalPath).absolutePath(), directory);
        QVERIFY2(audioError.isEmpty(), qPrintable(audioError));
        QVERIFY(repeatedAudioError.contains(QStringLiteral("already claimed")));
        QVERIFY(QDir(directory).entryList(QDir::Files | QDir::Hidden).isEmpty());
    }

    void extendedLengthTransactions_data() {
        QTest::addColumn<int>("lockLength");
        QTest::addColumn<bool>("unicode");
        QTest::addColumn<bool>("commitResult");
        for (int length : {213, 259, 260, 275}) {
            for (bool unicode : {false, true}) {
                for (bool commit : {false, true}) {
                    const QByteArray row = QByteArray::number(length) + (unicode ? "-unicode" : "-ascii")
                        + (commit ? "-commit" : "-discard");
                    QTest::newRow(row.constData()) << length << unicode << commit;
                }
            }
        }
    }

    void extendedLengthTransactions() {
        QFETCH(int, lockLength);
        QFETCH(bool, unicode);
        QFETCH(bool, commitResult);
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const int padding = lockLength - root.path().size() - 2
            - QStringLiteral(".airplay-recording-0123456789abcdef0123456789abcdef.lock").size();
        QVERIFY(padding > 2 && padding < 255);
        const QString segment = QString(padding - (unicode ? 2 : 0), QChar('x'))
            + (unicode ? QStringLiteral("目录") : QString());
        const QString directory = root.filePath(segment);
        QCOMPARE(lockPath(directory).size(), lockLength);
        QVERIFY(QDir().mkpath(directory));
        const QString userFile = QDir(directory).filePath(QStringLiteral("user.mp4"));
        const QString neighbor = root.filePath(QStringLiteral("neighbor.keep"));
        writeBytes(userFile, "USER-MUST-STAY");
        writeBytes(neighbor, "NEIGHBOR-MUST-STAY");

        const auto result = RecordingFileTransaction::reserve(directory, kLocalNow, kUuid);
        QVERIFY2(result.reservation.has_value(), qPrintable(result.error));
        const auto reservation = *result.reservation;
        QVERIFY(!reservation.finalPath.startsWith(QStringLiteral("//?/")));
        const auto hidden = [](const QString &path) {
            const std::wstring extended = (QStringLiteral("\\\\?\\")
                + QDir::toNativeSeparators(path)).toStdWString();
            const DWORD attributes = GetFileAttributesW(extended.c_str());
            return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_HIDDEN);
        };
        const bool lockHidden = hidden(lockPath(directory));
        const bool videoHidden = hidden(reservation.videoSpoolPath);
        const bool mp4Hidden = hidden(reservation.temporaryMp4Path);
        const QString audioError = RecordingFileTransaction::claimOptionalAudioSpool(reservation.audioSpoolPath);
        const bool audioHidden = audioError.isEmpty() && hidden(reservation.audioSpoolPath);
        QString commitError;
        if (commitResult) {
            writeBytes(reservation.temporaryMp4Path, "DIAGNOSTIC-NOT-MEDIA");
            commitError = RecordingFileTransaction::commit(reservation);
        }
        RecordingFileTransaction::discard(reservation);

        QVERIFY(lockHidden && videoHidden && mp4Hidden && audioHidden);
        QVERIFY2(audioError.isEmpty(), qPrintable(audioError));
        QVERIFY2(commitError.isEmpty(), qPrintable(commitError));
        for (const QString &path : {lockPath(directory), reservation.videoSpoolPath,
                                   reservation.audioSpoolPath, reservation.temporaryMp4Path}) {
            QVERIFY2(!QFileInfo::exists(path), qPrintable(path));
        }
        if (commitResult) {
            QCOMPARE(readBytes(reservation.finalPath), QByteArray("DIAGNOSTIC-NOT-MEDIA"));
            QVERIFY(!hidden(reservation.finalPath));
        } else {
            QVERIFY(!QFileInfo::exists(reservation.finalPath));
        }
        QVERIFY(QDir(directory).entryList({QStringLiteral("*.rmlock")},
                    QDir::Files | QDir::Hidden).isEmpty());
        QCOMPARE(readBytes(userFile), QByteArray("USER-MUST-STAY"));
        QCOMPARE(readBytes(neighbor), QByteArray("NEIGHBOR-MUST-STAY"));
        const auto next = RecordingFileTransaction::reserve(directory, kLocalNow, kUuid);
        const bool nextAcquired = next.reservation.has_value();
        if (next.reservation) RecordingFileTransaction::discard(*next.reservation);
        QVERIFY2(nextAcquired, qPrintable(next.error));
    }

    void extendedLengthLiveLockAndCrashRecovery_data() {
        QTest::addColumn<int>("lockLength");
        QTest::addColumn<bool>("unicode");
        for (int length : {213, 259, 260, 275}) {
            for (bool unicode : {false, true}) {
                const QByteArray row = QByteArray::number(length) + (unicode ? "-unicode" : "-ascii");
                QTest::newRow(row.constData()) << length << unicode;
            }
        }
    }

    void extendedLengthLiveLockAndCrashRecovery() {
        QFETCH(int, lockLength);
        QFETCH(bool, unicode);
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const int padding = lockLength - root.path().size() - 2
            - QStringLiteral(".airplay-recording-dddddddddddddddddddddddddddddddd.lock").size();
        QVERIFY(padding > 2 && padding < 255);
        const QString directory = root.filePath(QString(padding - (unicode ? 2 : 0), QChar('x'))
            + (unicode ? QStringLiteral("目录") : QString()));
        QVERIFY(QDir().mkpath(directory));
        const QString childId = QStringLiteral("dddddddddddddddddddddddddddddddd");
        const QString childUuid = QStringLiteral("dddddddd-dddd-dddd-dddd-dddddddddddd");
        const QString exactLock = lockPath(directory, childId);
        QCOMPARE(exactLock.size(), lockLength);
        const QString userFile = QDir(directory).filePath(QStringLiteral("user.mp4"));
        const QString nearLock = exactLock + QStringLiteral(".bak");
        const QString neighbor = root.filePath(QStringLiteral("neighbor.keep"));
        writeBytes(userFile, "USER-MUST-STAY");
        writeBytes(nearLock, "NEAR-LOCK-MUST-STAY");
        writeBytes(neighbor, "NEIGHBOR-MUST-STAY");
        QProcess child;
        child.setProcessChannelMode(QProcess::MergedChannels);
        child.start(QCoreApplication::applicationFilePath(),
            {QStringLiteral("--recording-lock-helper"), directory, childUuid});
        const bool started = child.waitForStarted(5000);
        const bool ready = started && child.waitForReadyRead(5000);
        const QByteArray childOutput = child.readAll();
        if (!ready || !childOutput.contains("READY")) {
            child.kill();
            child.waitForFinished(5000);
            QFAIL(childOutput.constData());
        }
        const QByteArray lockContents = readBytes(exactLock);
        const QStringList liveDeleted = RecordingFileTransaction::cleanupStaleTemporaryFiles(directory);
        const auto competitor = RecordingFileTransaction::reserve(directory, kLocalNow, QUuid(childUuid));
        const bool lockPreserved = readBytes(exactLock) == lockContents;
        child.kill();
        const bool childExited = child.waitForFinished(5000);
        QVERIFY(childExited);
        QVERIFY(liveDeleted.isEmpty());
        QVERIFY(!competitor.reservation.has_value());
        QVERIFY(lockPreserved);
        const QStringList staleDeleted =
            RecordingFileTransaction::cleanupStaleTemporaryFiles(directory);
        QCOMPARE(staleDeleted.size(), 2);
        for (const QString &path : staleDeleted) {
            QVERIFY(QFileInfo(path).fileName().contains(childId));
            QVERIFY(!QFileInfo::exists(path));
        }
        QVERIFY(!QFileInfo::exists(exactLock));
        QVERIFY(!QFileInfo::exists(exactLock + QStringLiteral(".rmlock")));
        QVERIFY(RecordingFileTransaction::cleanupStaleTemporaryFiles(directory).isEmpty());
        QCOMPARE(readBytes(userFile), QByteArray("USER-MUST-STAY"));
        QCOMPARE(readBytes(nearLock), QByteArray("NEAR-LOCK-MUST-STAY"));
        QCOMPARE(readBytes(neighbor), QByteArray("NEIGHBOR-MUST-STAY"));
    }
#endif


    void reserveUsesBaseNameInEmptyDirectory() {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());

        const RecordingFileReservation reservation = reserveOrFail(directory.path());

        QCOMPARE(reservation.finalPath,
                 directory.filePath(QStringLiteral("AirPlay Recording 2026-07-13 09-08-07.mp4")));
        RecordingFileTransaction::discard(reservation);
    }

    void reserveUsesSecondNameWhenBaseExistsWithoutTouchingIt() {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const QString base = directory.filePath(QStringLiteral("AirPlay Recording 2026-07-13 09-08-07.mp4"));
        writeBytes(base, "base bytes");

        const RecordingFileReservation reservation = reserveOrFail(directory.path());

        QCOMPARE(reservation.finalPath,
                 directory.filePath(QStringLiteral("AirPlay Recording 2026-07-13 09-08-07-2.mp4")));
        QCOMPARE(readBytes(base), QByteArray("base bytes"));
        RecordingFileTransaction::discard(reservation);
        QCOMPARE(readBytes(base), QByteArray("base bytes"));
    }

    void reserveUsesThirdNameWhenBaseAndSecondExistWithoutTouchingThem() {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const QString base = directory.filePath(QStringLiteral("AirPlay Recording 2026-07-13 09-08-07.mp4"));
        const QString second = directory.filePath(QStringLiteral("AirPlay Recording 2026-07-13 09-08-07-2.mp4"));
        writeBytes(base, "base bytes");
        writeBytes(second, "second bytes");

        const RecordingFileReservation reservation = reserveOrFail(directory.path());

        QCOMPARE(reservation.finalPath,
                 directory.filePath(QStringLiteral("AirPlay Recording 2026-07-13 09-08-07-3.mp4")));
        QCOMPARE(readBytes(base), QByteArray("base bytes"));
        QCOMPARE(readBytes(second), QByteArray("second bytes"));
        QVERIFY(!QFileInfo::exists(reservation.finalPath));
        RecordingFileTransaction::discard(reservation);
        QCOMPARE(readBytes(base), QByteArray("base bytes"));
        QCOMPARE(readBytes(second), QByteArray("second bytes"));
    }

    void reserveCreatesOnlyRequiredVideoAndMp4TemporaryFiles() {
        QTemporaryDir parent;
        QVERIFY(parent.isValid());
        const QString output = parent.filePath(QStringLiteral("new/nested/output"));

        const RecordingFileReservation reservation = reserveOrFail(output);

        const QString stagingDirectory = QFileInfo(reservation.videoSpoolPath).absolutePath();
        QVERIFY(stagingDirectory != QDir(output).absolutePath());
        QCOMPARE(QFileInfo(reservation.audioSpoolPath).absolutePath(), stagingDirectory);
        QCOMPARE(QFileInfo(reservation.temporaryMp4Path).absolutePath(), stagingDirectory);
        QCOMPARE(QFileInfo(reservation.finalPath).absolutePath(), QDir(output).absolutePath());
        QCOMPARE(QFileInfo(reservation.videoSpoolPath).fileName(),
                 QStringLiteral(".airplay-recording-%1.video.mkv.part").arg(kId));
        QCOMPARE(QFileInfo(reservation.audioSpoolPath).fileName(),
                 QStringLiteral(".airplay-recording-%1.audio.mka.part").arg(kId));
        QCOMPARE(QFileInfo(reservation.temporaryMp4Path).fileName(),
                 QStringLiteral(".airplay-recording-%1.mp4.part").arg(kId));
        for (const QString &path : {reservation.videoSpoolPath, reservation.temporaryMp4Path}) {
            const QFileInfo info(path);
            QVERIFY(info.isFile());
            QCOMPARE(info.size(), 0);
#ifdef Q_OS_WIN
            const DWORD attributes = GetFileAttributesW(QDir::toNativeSeparators(path).toStdWString().c_str());
            QVERIFY(attributes != INVALID_FILE_ATTRIBUTES);
            QVERIFY(attributes & FILE_ATTRIBUTE_HIDDEN);
#endif
        }
        QVERIFY(!QFileInfo::exists(reservation.audioSpoolPath));
        RecordingFileTransaction::discard(reservation);
    }

    void reserveFailsWhenParentIsFile() {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const QString parentFile = directory.filePath(QStringLiteral("not-a-directory"));
        writeBytes(parentFile, "keep");

        const RecordingFileReservationResult result = RecordingFileTransaction::reserve(
            QDir(parentFile).filePath(QStringLiteral("child")), kLocalNow, kUuid);

        QVERIFY(!result.reservation.has_value());
        QVERIFY(!result.error.isEmpty());
        QCOMPARE(readBytes(parentFile), QByteArray("keep"));
    }

    void reserveFailsInActuallyUnwritableDirectory() {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
#ifdef Q_OS_WIN
        DirectoryAccessDeny deny(directory.path(), FILE_ADD_FILE, NO_INHERITANCE);
        QVERIFY2(deny.active(), qPrintable(deny.error()));
        const RecordingFileReservationResult result =
            RecordingFileTransaction::reserve(directory.path(), kLocalNow, kUuid);
        deny.restore();

        QVERIFY(!result.reservation.has_value());
        QVERIFY(!result.error.isEmpty());
        QCOMPARE(QDir(directory.path()).entryList(QDir::Files | QDir::Hidden | QDir::NoDotAndDotDot).size(), 0);
#else
        const QFileDevice::Permissions original = QFileInfo(directory.path()).permissions();
        QVERIFY(QFile::setPermissions(directory.path(), QFileDevice::ReadOwner | QFileDevice::ExeOwner));
        const RecordingFileReservationResult result =
            RecordingFileTransaction::reserve(directory.path(), kLocalNow, kUuid);
        QFile::setPermissions(directory.path(), original);
        QVERIFY(!result.reservation.has_value());
        QVERIFY(!result.error.isEmpty());
#endif
    }

#ifdef Q_OS_WIN
    void reserveReportsHideFailureAndRollsBack_data() {
        QTest::addColumn<bool>("holdLockOpen");
        QTest::newRow("release-lock") << false;
        QTest::newRow("lock-removal-blocked") << true;
    }

    void reserveReportsHideFailureAndRollsBack() {
        QFETCH(bool, holdLockOpen);
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const QString transactionLock = lockPath(directory.path());
        const QString neighbor = directory.filePath(QStringLiteral("neighbor.keep"));
        writeBytes(neighbor, "unrelated file");

        QStringList hideAttempts;
        bool firstPartWasHidden = false;
        bool secondPartAndLockExisted = false;
        HANDLE lockReader = INVALID_HANDLE_VALUE;
        const auto hide = [&](const QString &path) -> unsigned long {
            hideAttempts.append(path);
            const auto nativePath = FileSystemPath::forIo(path).toStdWString();
            const DWORD attributes = GetFileAttributesW(nativePath.c_str());
            if (attributes == INVALID_FILE_ATTRIBUTES) return GetLastError();
            if (hideAttempts.size() == 2) {
                const auto videoPath =
                    FileSystemPath::forIo(hideAttempts.first()).toStdWString();
                const DWORD videoAttributes = GetFileAttributesW(videoPath.c_str());
                firstPartWasHidden = videoAttributes != INVALID_FILE_ATTRIBUTES &&
                                     (videoAttributes & FILE_ATTRIBUTE_HIDDEN);
                secondPartAndLockExisted = QFileInfo::exists(path) && QFileInfo::exists(transactionLock);
                if (holdLockOpen) {
                    const auto nativeLock = FileSystemPath::forIo(transactionLock).toStdWString();
                    lockReader = CreateFileW(nativeLock.c_str(), GENERIC_READ,
                        FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
                }
                return ERROR_ACCESS_DENIED;
            }
            return SetFileAttributesW(nativePath.c_str(), attributes | FILE_ATTRIBUTE_HIDDEN)
                ? ERROR_SUCCESS : GetLastError();
        };

        const RecordingFileReservationResult result =
            RecordingFileTransaction::reserveWithFileHider(directory.path(), kLocalNow, kUuid, hide);
        const bool openedLockReader = lockReader != INVALID_HANDLE_VALUE;
        if (openedLockReader) CloseHandle(lockReader);
        const auto cleanup = qScopeGuard([&] {
            if (result.reservation) RecordingFileTransaction::discard(*result.reservation);
        });

        QCOMPARE(hideAttempts.size(), 2);
        QCOMPARE(QFileInfo(hideAttempts.first()).absolutePath(),
                 QFileInfo(hideAttempts.last()).absolutePath());
        QVERIFY(QFileInfo(hideAttempts.first()).absolutePath() != directory.path());
        QVERIFY(firstPartWasHidden);
        QVERIFY(secondPartAndLockExisted);
        QVERIFY(!result.reservation.has_value());
        QVERIFY2(result.error.contains(QStringLiteral("hide"), Qt::CaseInsensitive),
                 qPrintable(result.error));
        QVERIFY2(result.error.contains(QStringLiteral("cleanup succeeded"), Qt::CaseInsensitive),
                 qPrintable(result.error));
        QVERIFY2(result.error.contains(hideAttempts.at(1)), qPrintable(result.error));
        QVERIFY2(result.error.contains(QStringLiteral("Windows error 5")), qPrintable(result.error));
        QCOMPARE(openedLockReader, holdLockOpen);
        QCOMPARE(result.error.contains(QStringLiteral("lock cleanup failed")), holdLockOpen);
        QCOMPARE(QFileInfo::exists(transactionLock), holdLockOpen);
        if (holdLockOpen) QVERIFY(QFile::remove(transactionLock));
        QCOMPARE(QDir(directory.path()).entryList(QDir::Files | QDir::Hidden),
                 QStringList{QStringLiteral("neighbor.keep")});
        QCOMPARE(readBytes(neighbor), QByteArray("unrelated file"));
    }
#endif

    void sharedDirectorySpoolSubstitutionsCannotReachPrivateStaging() {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const QString video = directory.filePath(
            QStringLiteral(".airplay-recording-%1.video.mkv.part").arg(kId));
        const QString audio = directory.filePath(
            QStringLiteral(".airplay-recording-%1.audio.mka.part").arg(kId));
        const QString mp4 = directory.filePath(
            QStringLiteral(".airplay-recording-%1.mp4.part").arg(kId));
        writeBytes(video, "foreign video");
        writeBytes(audio, "foreign audio");
        writeBytes(mp4, "foreign mp4");

        const RecordingFileReservationResult result =
            RecordingFileTransaction::reserve(directory.path(), kLocalNow, kUuid);

        QVERIFY2(result.reservation.has_value(), qPrintable(result.error));
        QVERIFY(result.reservation->videoSpoolPath != video);
        QVERIFY(result.reservation->audioSpoolPath != audio);
        QVERIFY(result.reservation->temporaryMp4Path != mp4);
        QCOMPARE(readBytes(video), QByteArray("foreign video"));
        QCOMPARE(readBytes(audio), QByteArray("foreign audio"));
        QCOMPARE(readBytes(mp4), QByteArray("foreign mp4"));
        RecordingFileTransaction::discard(*result.reservation);
        QCOMPARE(readBytes(video), QByteArray("foreign video"));
        QCOMPARE(readBytes(audio), QByteArray("foreign audio"));
        QCOMPARE(readBytes(mp4), QByteArray("foreign mp4"));
    }

    void sharedDirectorySpoolDirectoriesCannotBlockPrivateStaging() {
        QTemporaryDir fileDirectory;
        QVERIFY(fileDirectory.isValid());
        const QString foreignAudio = fileDirectory.filePath(
            QStringLiteral(".airplay-recording-%1.audio.mka.part").arg(kId));
        writeBytes(foreignAudio, "foreign audio bytes");

        const RecordingFileReservationResult fileResult =
            RecordingFileTransaction::reserve(fileDirectory.path(), kLocalNow, kUuid);

        QVERIFY2(fileResult.reservation.has_value(), qPrintable(fileResult.error));
        QCOMPARE(readBytes(foreignAudio), QByteArray("foreign audio bytes"));
        RecordingFileTransaction::discard(*fileResult.reservation);
        QCOMPARE(readBytes(foreignAudio), QByteArray("foreign audio bytes"));

        QTemporaryDir directoryDirectory;
        QVERIFY(directoryDirectory.isValid());
        const QString foreignAudioDirectory = directoryDirectory.filePath(
            QStringLiteral(".airplay-recording-%1.audio.mka.part").arg(kId));
        QVERIFY(QDir().mkdir(foreignAudioDirectory));

        const RecordingFileReservationResult directoryResult =
            RecordingFileTransaction::reserve(directoryDirectory.path(), kLocalNow, kUuid);

        QVERIFY2(directoryResult.reservation.has_value(), qPrintable(directoryResult.error));
        QVERIFY(QFileInfo(foreignAudioDirectory).isDir());
        RecordingFileTransaction::discard(*directoryResult.reservation);
        QVERIFY(QFileInfo(foreignAudioDirectory).isDir());
    }

    void commitRejectsEmptyMp4ResultWithSpecificPathAndReason() {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        RecordingFileReservation empty = reserveOrFail(directory.path());
        const QString error = RecordingFileTransaction::commit(empty);
        QVERIFY2(error.contains(QStringLiteral("empty"), Qt::CaseInsensitive), qPrintable(error));
        QVERIFY2(error.contains(empty.temporaryMp4Path), qPrintable(error));
        QVERIFY(QFileInfo::exists(empty.temporaryMp4Path));
        RecordingFileTransaction::discard(empty);
    }

    void commitRejectsMissingMp4ResultWithSpecificPathAndReason() {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());

        RecordingFileReservation missing = reserveOrFail(
            directory.path(), QUuid(QStringLiteral("11111111-1111-1111-1111-111111111111")));
        QVERIFY(QFile::remove(missing.temporaryMp4Path));
        const QString error = RecordingFileTransaction::commit(missing);
        QVERIFY2(error.contains(QStringLiteral("missing"), Qt::CaseInsensitive), qPrintable(error));
        QVERIFY2(!error.contains(QStringLiteral("not a regular file"), Qt::CaseInsensitive),
                 qPrintable(error));
        QVERIFY2(error.contains(missing.temporaryMp4Path), qPrintable(error));
        QVERIFY(!QFileInfo::exists(missing.finalPath));
        RecordingFileTransaction::discard(missing);
    }

    void commitRejectsNonRegularMp4ResultWithSpecificPathAndReason() {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());

        RecordingFileReservation nonRegular = reserveOrFail(
            directory.path(), QUuid(QStringLiteral("22222222-2222-2222-2222-222222222222")));
        QVERIFY(QFile::remove(nonRegular.temporaryMp4Path));
        QVERIFY(QDir().mkdir(nonRegular.temporaryMp4Path));
        const QString error = RecordingFileTransaction::commit(nonRegular);
        QVERIFY2(error.contains(QStringLiteral("not a regular file"), Qt::CaseInsensitive),
                 qPrintable(error));
        QVERIFY2(!error.contains(QStringLiteral("missing"), Qt::CaseInsensitive), qPrintable(error));
        QVERIFY2(error.contains(nonRegular.temporaryMp4Path), qPrintable(error));
        QVERIFY(!QFileInfo::exists(nonRegular.finalPath));
        QDir(nonRegular.temporaryMp4Path).removeRecursively();
        RecordingFileTransaction::discard(nonRegular);
    }

    void commitRenamesWithoutOverwriteAndDeletesSpools() {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const RecordingFileReservation reservation = reserveOrFail(directory.path());
        writeBytes(reservation.videoSpoolPath, "video spool");
        QCOMPARE(RecordingFileTransaction::claimOptionalAudioSpool(reservation.audioSpoolPath),
                 QString());
        writeBytes(reservation.audioSpoolPath, "audio spool");
        writeBytes(reservation.temporaryMp4Path, "final mp4");
#ifdef Q_OS_WIN
        const std::wstring nativeTemporary =
            QDir::toNativeSeparators(reservation.temporaryMp4Path).toStdWString();
        const DWORD temporaryAttributes = GetFileAttributesW(nativeTemporary.c_str());
        QVERIFY(temporaryAttributes != INVALID_FILE_ATTRIBUTES);
        QVERIFY(SetFileAttributesW(nativeTemporary.c_str(),
                                   temporaryAttributes | FILE_ATTRIBUTE_HIDDEN |
                                       FILE_ATTRIBUTE_ARCHIVE));
#endif

        QCOMPARE(RecordingFileTransaction::commit(reservation), QString());

        QCOMPARE(readBytes(reservation.finalPath), QByteArray("final mp4"));
#ifdef Q_OS_WIN
        const DWORD finalAttributes = GetFileAttributesW(
            QDir::toNativeSeparators(reservation.finalPath).toStdWString().c_str());
        QVERIFY(finalAttributes != INVALID_FILE_ATTRIBUTES);
        QCOMPARE(finalAttributes & FILE_ATTRIBUTE_HIDDEN, DWORD(0));
        QVERIFY(finalAttributes & FILE_ATTRIBUTE_ARCHIVE);
#endif
        QVERIFY(!QFileInfo::exists(reservation.temporaryMp4Path));
        QVERIFY(!QFileInfo::exists(reservation.videoSpoolPath));
        QVERIFY(!QFileInfo::exists(reservation.audioSpoolPath));

        RecordingFileTransaction::discard(reservation);
        QCOMPARE(readBytes(reservation.finalPath), QByteArray("final mp4"));
    }

#ifdef Q_OS_WIN
    void sameVolumeCommitInheritsOutputPermissions_data() {
        QTest::addColumn<bool>("collide");
        QTest::newRow("publish") << false;
        QTest::newRow("rollback-and-retry") << true;
    }

    void sameVolumeCommitInheritsOutputPermissions() {
        QFETCH(bool, collide);
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        auto nativeDirectory = FileSystemPath::forIo(directory.path()).toStdWString();
        alignas(DWORD) BYTE reader[SECURITY_MAX_SID_SIZE]{};
        DWORD readerSize = sizeof(reader);
        QVERIFY(CreateWellKnownSid(WinLocalServiceSid, nullptr, reader, &readerSize));

        PSECURITY_DESCRIPTOR descriptor = nullptr;
        PACL directoryDacl = nullptr;
        QCOMPARE(GetNamedSecurityInfoW(nativeDirectory.data(), SE_FILE_OBJECT,
                                       DACL_SECURITY_INFORMATION, nullptr, nullptr,
                                       &directoryDacl, nullptr, &descriptor), DWORD(ERROR_SUCCESS));
        const auto freeDescriptor = qScopeGuard([&] { LocalFree(descriptor); });
        EXPLICIT_ACCESSW inheritedRead{};
        inheritedRead.grfAccessPermissions = FILE_GENERIC_READ;
        inheritedRead.grfAccessMode = GRANT_ACCESS;
        inheritedRead.grfInheritance = OBJECT_INHERIT_ACE | INHERIT_ONLY_ACE;
        inheritedRead.Trustee.TrusteeForm = TRUSTEE_IS_SID;
        inheritedRead.Trustee.TrusteeType = TRUSTEE_IS_WELL_KNOWN_GROUP;
        inheritedRead.Trustee.ptstrName = reinterpret_cast<LPWSTR>(reader);
        PACL sharedDacl = nullptr;
        QCOMPARE(SetEntriesInAclW(1, &inheritedRead, directoryDacl, &sharedDacl),
                 DWORD(ERROR_SUCCESS));
        const auto freeSharedDacl = qScopeGuard([&] { LocalFree(sharedDacl); });
        QCOMPARE(SetNamedSecurityInfoW(nativeDirectory.data(), SE_FILE_OBJECT,
                                      DACL_SECURITY_INFORMATION, nullptr, nullptr,
                                      sharedDacl, nullptr), DWORD(ERROR_SUCCESS));

        const QString ordinary = directory.filePath(QStringLiteral("ordinary.mp4"));
        writeBytes(ordinary, "ordinary output");
        const DaclSnapshot expected = readDacl(ordinary, reader);
        QVERIFY(expected.inheritedReader);
        QVERIFY(!expected.protectedDacl);

        const RecordingFileReservation reservation = reserveOrFail(directory.path());
        QVERIFY(!reservation.finalPath.isEmpty());
        const auto discard = qScopeGuard([&] { RecordingFileTransaction::discard(reservation); });
        writeBytes(reservation.temporaryMp4Path, "complete recording");
        const DaclSnapshot source = readDacl(reservation.temporaryMp4Path, reader);
        QVERIFY(!source.bytes.isEmpty());
        QVERIFY(!source.inheritedReader);
        const quint64 sourceIndex = recordingFileIndex(reservation.temporaryMp4Path);
        QVERIFY(sourceIndex != 0);

        if (collide) {
            const QString error = RecordingFileTransaction::commitWithFileMover(reservation, [&] {
                writeBytes(reservation.finalPath, "other recording");
                return DWORD{ERROR_SUCCESS};
            });
            QVERIFY2(error.contains(reservation.finalPath), qPrintable(error));
            QCOMPARE(readBytes(reservation.finalPath), QByteArray("other recording"));
            QCOMPARE(readBytes(reservation.temporaryMp4Path), QByteArray("complete recording"));
            QCOMPARE(recordingFileIndex(reservation.temporaryMp4Path), sourceIndex);
            const DaclSnapshot restored = readDacl(reservation.temporaryMp4Path, reader);
            QCOMPARE(restored.bytes, source.bytes);
            QCOMPARE(restored.protectedDacl, source.protectedDacl);
            const DWORD attributes = GetFileAttributesW(
                FileSystemPath::forIo(reservation.temporaryMp4Path).toStdWString().c_str());
            QVERIFY(attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_HIDDEN));
            QVERIFY(QFile::remove(reservation.finalPath));
        }

        const QString error = RecordingFileTransaction::commit(reservation);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QCOMPARE(readBytes(reservation.finalPath), QByteArray("complete recording"));
        QCOMPARE(recordingFileIndex(reservation.finalPath), sourceIndex);
        const DaclSnapshot published = readDacl(reservation.finalPath, reader);
        QVERIFY(published.inheritedReader);
        QCOMPARE(published.bytes, expected.bytes);
        QCOMPARE(published.protectedDacl, expected.protectedDacl);
        QVERIFY(!QFileInfo::exists(reservation.temporaryMp4Path));
        QCOMPARE(QDir(directory.path()).entryList(QDir::Files | QDir::Hidden),
                 QStringList({QFileInfo(reservation.finalPath).fileName(), QFileInfo(ordinary).fileName()}));
    }
#endif

    void externalFinalCollisionPreservesBothFilesAndDiscardDoesNotDeleteExternalFinal() {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const RecordingFileReservation reservation = reserveOrFail(directory.path());
        writeBytes(reservation.temporaryMp4Path, "new mp4");
        writeBytes(reservation.finalPath, "external mp4");

        const QString error = RecordingFileTransaction::commit(reservation);

        QVERIFY2(error.contains(reservation.finalPath), qPrintable(error));
        QCOMPARE(readBytes(reservation.finalPath), QByteArray("external mp4"));
        QCOMPARE(readBytes(reservation.temporaryMp4Path), QByteArray("new mp4"));

        RecordingFileTransaction::discard(reservation);
        QCOMPARE(readBytes(reservation.finalPath), QByteArray("external mp4"));
        QVERIFY(!QFileInfo::exists(reservation.temporaryMp4Path));
        QVERIFY(!QFileInfo::exists(reservation.videoSpoolPath));
        QVERIFY(!QFileInfo::exists(reservation.audioSpoolPath));
    }

#ifdef Q_OS_WIN
    void crossVolumeCommitRequiresAnExclusiveDestinationStageAndCanRetry_data() {
        QTest::addColumn<bool>("longPath");
        QTest::newRow("standard-path") << false;
        QTest::newRow("long-unicode-path") << true;
    }

    void crossVolumeCommitRequiresAnExclusiveDestinationStageAndCanRetry() {
        QFETCH(bool, longPath);
        QTemporaryDir source;
        QTemporaryDir directory;
        QVERIFY(source.isValid() && directory.isValid());
        const QString output = longPath
            ? directory.filePath(QString(140, QChar('a')) + QStringLiteral("/目录") +
                                 QString(140, QChar('b')))
            : directory.path();
        QVERIFY(QDir().mkpath(output));
        const RecordingFileReservation reservation = publicationFixture(source, output);
        if (longPath) QVERIFY(reservation.finalPath.size() > MAX_PATH);
        const QString destinationStage = QDir(output).filePath(
            QFileInfo(reservation.temporaryMp4Path).fileName());
        const QByteArray recording(640 * 1024, 'm');
        writeBytes(reservation.temporaryMp4Path, recording);
        writeBytes(destinationStage, "existing destination stage");
        const auto forceCrossVolume = []() -> unsigned long { return ERROR_NOT_SAME_DEVICE; };

        const QString error = RecordingFileTransaction::commitWithFileMover(
            reservation, forceCrossVolume);

        QVERIFY2(error.contains(destinationStage), qPrintable(error));
        QVERIFY(!QFileInfo::exists(reservation.finalPath));
        QCOMPARE(readBytes(destinationStage), QByteArray("existing destination stage"));
        QCOMPARE(readBytes(reservation.temporaryMp4Path), recording);
        QVERIFY(QFile::remove(destinationStage));

        QCOMPARE(RecordingFileTransaction::commitWithFileMover(reservation, forceCrossVolume),
                 QString());
        QCOMPARE(readBytes(reservation.finalPath), recording);
        QVERIFY(!QFileInfo::exists(destinationStage));
        QVERIFY(!QFileInfo::exists(reservation.temporaryMp4Path));
        const DWORD attributes = GetFileAttributesW(
            FileSystemPath::forIo(reservation.finalPath).toStdWString().c_str());
        QVERIFY(attributes != INVALID_FILE_ATTRIBUTES);
        QCOMPARE(attributes & FILE_ATTRIBUTE_HIDDEN, DWORD(0));
    }

    void crossVolumeCommitPreservesFinalCreatedAfterPreflight() {
        QTemporaryDir source;
        QTemporaryDir directory;
        QVERIFY(source.isValid() && directory.isValid());
        const RecordingFileReservation reservation = publicationFixture(source, directory.path());
        const QString destinationStage = directory.filePath(
            QFileInfo(reservation.temporaryMp4Path).fileName());
        writeBytes(reservation.temporaryMp4Path, "completed recording");

        const QString error = RecordingFileTransaction::commitWithFileMover(reservation, [&] {
            writeBytes(reservation.finalPath, "existing final");
            return ERROR_NOT_SAME_DEVICE;
        });

        QVERIFY2(error.contains(reservation.finalPath), qPrintable(error));
        QCOMPARE(readBytes(reservation.finalPath), QByteArray("existing final"));
        QCOMPARE(readBytes(reservation.temporaryMp4Path), QByteArray("completed recording"));
        QVERIFY(!QFileInfo::exists(destinationStage));
    }
#endif

    void discardWithMissingTempNeverDeletesExternalFinal() {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const RecordingFileReservation reservation = reserveOrFail(directory.path());
        QVERIFY(QFile::remove(reservation.temporaryMp4Path));
        writeBytes(reservation.finalPath, "external survives");

        RecordingFileTransaction::discard(reservation);

        QCOMPARE(readBytes(reservation.finalPath), QByteArray("external survives"));
        QVERIFY(!QFileInfo::exists(reservation.videoSpoolPath));
        QVERIFY(!QFileInfo::exists(reservation.audioSpoolPath));
    }

    void commitCleanupFailureDoesNotPublishFinalAndCanBeRetried() {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const RecordingFileReservation reservation = reserveOrFail(directory.path());
        writeBytes(reservation.temporaryMp4Path, "committed");
        QVERIFY(QFile::remove(reservation.videoSpoolPath));
        QVERIFY(QDir().mkdir(reservation.videoSpoolPath));

        const QString error = RecordingFileTransaction::commit(reservation);

        QVERIFY2(error.contains(QStringLiteral("cleanup"), Qt::CaseInsensitive), qPrintable(error));
        QVERIFY2(error.contains(QStringLiteral("failed"), Qt::CaseInsensitive), qPrintable(error));
        QVERIFY2(error.contains(reservation.videoSpoolPath), qPrintable(error));
        QVERIFY(!QFileInfo::exists(reservation.finalPath));
        QCOMPARE(readBytes(reservation.temporaryMp4Path), QByteArray("committed"));
#ifdef Q_OS_WIN
        const DWORD temporaryAttributes = GetFileAttributesW(
            QDir::toNativeSeparators(reservation.temporaryMp4Path).toStdWString().c_str());
        QVERIFY(temporaryAttributes != INVALID_FILE_ATTRIBUTES);
        QVERIFY(temporaryAttributes & FILE_ATTRIBUTE_HIDDEN);
#endif
        QVERIFY(QFileInfo(reservation.videoSpoolPath).isDir());
        QVERIFY(!QFileInfo::exists(reservation.audioSpoolPath));
        QDir(reservation.videoSpoolPath).removeRecursively();

        QCOMPARE(RecordingFileTransaction::commit(reservation), QString());
        QCOMPARE(readBytes(reservation.finalPath), QByteArray("committed"));
    }

    void renameFailureRestoresHiddenTemporaryMp4() {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        RecordingFileReservation reservation = reserveOrFail(directory.path());
        writeBytes(reservation.temporaryMp4Path, "retryable");
        reservation.finalPath = directory.filePath(QStringLiteral("missing/final.mp4"));

        const QString error = RecordingFileTransaction::commit(reservation);

        QVERIFY2(error.contains(reservation.finalPath), qPrintable(error));
        QVERIFY(!QFileInfo::exists(reservation.finalPath));
        QCOMPARE(readBytes(reservation.temporaryMp4Path), QByteArray("retryable"));
#ifdef Q_OS_WIN
        const DWORD attributes = GetFileAttributesW(
            QDir::toNativeSeparators(reservation.temporaryMp4Path).toStdWString().c_str());
        QVERIFY(attributes != INVALID_FILE_ATTRIBUTES);
        QVERIFY(attributes & FILE_ATTRIBUTE_HIDDEN);
#endif
        RecordingFileTransaction::discard(reservation);
        QVERIFY(!QFileInfo::exists(lockPath(directory.path())));
    }

    void discardRemovesAllOwnedTemporaryFiles() {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const RecordingFileReservation reservation = reserveOrFail(directory.path());
        QCOMPARE(RecordingFileTransaction::claimOptionalAudioSpool(reservation.audioSpoolPath),
                 QString());
        writeBytes(reservation.audioSpoolPath, "optional audio");

        RecordingFileTransaction::discard(reservation);

        QVERIFY(!QFileInfo::exists(reservation.videoSpoolPath));
        QVERIFY(!QFileInfo::exists(reservation.audioSpoolPath));
        QVERIFY(!QFileInfo::exists(reservation.temporaryMp4Path));
        QVERIFY(!QFileInfo::exists(reservation.finalPath));
    }

    void claimOptionalAudioCreatesHiddenEmptyFileAndDuplicateDoesNotTruncate() {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const RecordingFileReservation reservation = reserveOrFail(directory.path());

        QCOMPARE(RecordingFileTransaction::claimOptionalAudioSpool(reservation.audioSpoolPath),
                 QString());

        const QFileInfo audioInfo(reservation.audioSpoolPath);
        QVERIFY(audioInfo.isFile());
        QCOMPARE(audioInfo.size(), 0);
#ifdef Q_OS_WIN
        const DWORD attributes = GetFileAttributesW(
            QDir::toNativeSeparators(reservation.audioSpoolPath).toStdWString().c_str());
        QVERIFY(attributes != INVALID_FILE_ATTRIBUTES);
        QVERIFY(attributes & FILE_ATTRIBUTE_HIDDEN);
#endif
        writeBytes(reservation.audioSpoolPath, "claimed audio bytes");

        const QString duplicateError =
            RecordingFileTransaction::claimOptionalAudioSpool(reservation.audioSpoolPath);

        QVERIFY2(!duplicateError.isEmpty(), qPrintable(duplicateError));
        QVERIFY2(duplicateError.contains(reservation.audioSpoolPath), qPrintable(duplicateError));
        QCOMPARE(readBytes(reservation.audioSpoolPath), QByteArray("claimed audio bytes"));
        RecordingFileTransaction::discard(reservation);
    }

    void claimOptionalAudioRequiresMatchingActiveReservationLock() {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const QString audioPath = directory.filePath(
            QStringLiteral(".airplay-recording-%1.audio.mka.part").arg(kId));

        const QString error = RecordingFileTransaction::claimOptionalAudioSpool(audioPath);

        QVERIFY2(error.contains(QStringLiteral("lock"), Qt::CaseInsensitive), qPrintable(error));
        QVERIFY2(error.contains(audioPath), qPrintable(error));
        QVERIFY(!QFileInfo::exists(audioPath));
    }

    void unclaimedAudioInsidePrivateStagingIsRemovedByDiscard() {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const RecordingFileReservation reservation = reserveOrFail(directory.path());
        writeBytes(reservation.audioSpoolPath, "foreign after reserve");

        const QString error =
            RecordingFileTransaction::claimOptionalAudioSpool(reservation.audioSpoolPath);

        QVERIFY2(!error.isEmpty(), qPrintable(error));
        QVERIFY2(error.contains(reservation.audioSpoolPath), qPrintable(error));
        QCOMPARE(readBytes(reservation.audioSpoolPath), QByteArray("foreign after reserve"));
        RecordingFileTransaction::discard(reservation);
        QVERIFY(!QFileInfo::exists(reservation.audioSpoolPath));

        QTemporaryDir directoryDirectory;
        QVERIFY(directoryDirectory.isValid());
        const RecordingFileReservation directoryReservation =
            reserveOrFail(directoryDirectory.path(),
                          QUuid(QStringLiteral("33333333-3333-3333-3333-333333333333")));
        QVERIFY(QDir().mkdir(directoryReservation.audioSpoolPath));

        const QString directoryError = RecordingFileTransaction::claimOptionalAudioSpool(
            directoryReservation.audioSpoolPath);

        QVERIFY2(!directoryError.isEmpty(), qPrintable(directoryError));
        QVERIFY(QFileInfo(directoryReservation.audioSpoolPath).isDir());
        RecordingFileTransaction::discard(directoryReservation);
        QVERIFY(!QFileInfo::exists(directoryReservation.audioSpoolPath));
    }

    void videoOnlyCommitRemovesUnclaimedPrivateStagingAudio() {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const RecordingFileReservation reservation = reserveOrFail(directory.path());
        writeBytes(reservation.audioSpoolPath, "unclaimed foreign audio");
        writeBytes(reservation.temporaryMp4Path, "video only mp4");

        QCOMPARE(RecordingFileTransaction::commit(reservation), QString());

        QCOMPARE(readBytes(reservation.finalPath), QByteArray("video only mp4"));
        QVERIFY(!QFileInfo::exists(reservation.audioSpoolPath));
    }

    void commitTreatsExternallyRemovedClaimedAudioAsSuccessfulCleanup() {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const RecordingFileReservation reservation = reserveOrFail(directory.path());
        QCOMPARE(RecordingFileTransaction::claimOptionalAudioSpool(reservation.audioSpoolPath),
                 QString());
        QVERIFY(QFile::remove(reservation.audioSpoolPath));
        writeBytes(reservation.temporaryMp4Path, "no audio remains");

        QCOMPARE(RecordingFileTransaction::commit(reservation), QString());

        QCOMPARE(readBytes(reservation.finalPath), QByteArray("no audio remains"));
        QVERIFY(!QFileInfo::exists(reservation.audioSpoolPath));
    }

    void claimedAudioCleanupFailureRetainsOwnershipForCommitRetry() {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const RecordingFileReservation reservation = reserveOrFail(directory.path());
        QCOMPARE(RecordingFileTransaction::claimOptionalAudioSpool(reservation.audioSpoolPath),
                 QString());
        QVERIFY(QFile::remove(reservation.audioSpoolPath));
        QVERIFY(QDir().mkdir(reservation.audioSpoolPath));
        writeBytes(reservation.temporaryMp4Path, "retry audio cleanup");

        const QString error = RecordingFileTransaction::commit(reservation);

        QVERIFY2(error.contains(reservation.audioSpoolPath), qPrintable(error));
        QVERIFY(!QFileInfo::exists(reservation.finalPath));
        QVERIFY(QFileInfo(reservation.audioSpoolPath).isDir());
        QDir(reservation.audioSpoolPath).removeRecursively();

        QCOMPARE(RecordingFileTransaction::commit(reservation), QString());
        QCOMPARE(readBytes(reservation.finalPath), QByteArray("retry audio cleanup"));
    }

    void cleanupSkipsClaimedAudioWhileReservationIsActive() {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const RecordingFileReservation reservation = reserveOrFail(directory.path());
        QCOMPARE(RecordingFileTransaction::claimOptionalAudioSpool(reservation.audioSpoolPath),
                 QString());

        const QStringList deleted =
            RecordingFileTransaction::cleanupStaleTemporaryFiles(directory.path());

        QVERIFY(deleted.isEmpty());
        QVERIFY(QFileInfo::exists(reservation.audioSpoolPath));
        RecordingFileTransaction::discard(reservation);
    }

    void cleanupDeletesOnlyExactRegularTemporaryFilePatternsInSortedOrder() {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const QString id = QStringLiteral("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa");
        const QStringList exactNames{
            QStringLiteral(".airplay-recording-%1.video.mkv.part").arg(id),
            QStringLiteral(".airplay-recording-%1.audio.mka.part").arg(id),
            QStringLiteral(".airplay-recording-%1.mp4.part").arg(id),
        };
        for (const QString &name : exactNames) writeBytes(directory.filePath(name), "stale");
        const QStringList keepNames{
            QStringLiteral("ordinary.mp4"),
            QStringLiteral("other.part"),
            QStringLiteral(".airplay-recording-BBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBB.mp4.part"),
            QStringLiteral(".airplay-recording-aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa.mp4.part"),
            QStringLiteral(".airplay-recording-%1.video.mp4.part").arg(id),
            QStringLiteral(".airplay-recording-%1.audio.mka.part.bak").arg(id),
        };
        for (const QString &name : keepNames) writeBytes(directory.filePath(name), "keep");
        const QString exactDirectory = directory.filePath(exactNames.first());
        QVERIFY(QFile::remove(exactDirectory));
        QVERIFY(QDir().mkdir(exactDirectory));

        QStringList expectedDeleted{
            QDir::cleanPath(directory.filePath(exactNames.at(1))),
            QDir::cleanPath(directory.filePath(exactNames.at(2))),
        };
        expectedDeleted.sort();
        const QStringList deleted = RecordingFileTransaction::cleanupStaleTemporaryFiles(directory.path());

        QCOMPARE(deleted, expectedDeleted);
        QVERIFY(QFileInfo(exactDirectory).isDir());
        for (const QString &name : keepNames) {
            QVERIFY2(readBytes(directory.filePath(name)) == QByteArray("keep"), qPrintable(name));
        }
    }

    void cleanupEmptyOrWhitespaceDirectoryIsNoOpInsteadOfUsingCurrentDirectory() {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const QString previousCurrent = QDir::currentPath();
        const QString stale = directory.filePath(QStringLiteral(
            ".airplay-recording-eeeeeeeeeeeeeeeeeeeeeeeeeeeeeeee.mp4.part"));
        writeBytes(stale, "must stay");
        QVERIFY(QDir::setCurrent(directory.path()));

        const QStringList emptyResult =
            RecordingFileTransaction::cleanupStaleTemporaryFiles(QString());
        const QStringList whitespaceResult =
            RecordingFileTransaction::cleanupStaleTemporaryFiles(QStringLiteral("   "));
        const bool restored = QDir::setCurrent(previousCurrent);

        QVERIFY(restored);
        QVERIFY(emptyResult.isEmpty());
        QVERIFY(whitespaceResult.isEmpty());
        QCOMPARE(readBytes(stale), QByteArray("must stay"));
    }

    void cleanupSkipsReservationHeldByCurrentProcessAndDiscardReleasesLock() {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const RecordingFileReservation reservation = reserveOrFail(directory.path());

        const QStringList deleted =
            RecordingFileTransaction::cleanupStaleTemporaryFiles(directory.path());
        const bool allRequiredTempsRemain =
            QFileInfo::exists(reservation.videoSpoolPath) &&
            QFileInfo::exists(reservation.temporaryMp4Path);
        const bool optionalAudioAbsent = !QFileInfo::exists(reservation.audioSpoolPath);
        const bool lockExistsWhileReserved = QFileInfo::exists(lockPath(directory.path()));
#ifdef Q_OS_WIN
        const DWORD lockAttributes = GetFileAttributesW(
            QDir::toNativeSeparators(lockPath(directory.path())).toStdWString().c_str());
        const bool lockIsHidden = lockAttributes != INVALID_FILE_ATTRIBUTES &&
                                  (lockAttributes & FILE_ATTRIBUTE_HIDDEN) != 0;
#endif
        RecordingFileTransaction::discard(reservation);

        QVERIFY(deleted.isEmpty());
        QVERIFY(allRequiredTempsRemain);
        QVERIFY(optionalAudioAbsent);
        QVERIFY(lockExistsWhileReserved);
#ifdef Q_OS_WIN
        QVERIFY(lockIsHidden);
#endif
        QVERIFY(!QFileInfo::exists(lockPath(directory.path())));
    }

    void cleanupSkipsOtherProcessLiveLockThenReclaimsCrashStaleLock() {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const QString helperId = QStringLiteral("dddddddddddddddddddddddddddddddd");
        const QString helperUuid = QStringLiteral("dddddddd-dddd-dddd-dddd-dddddddddddd");
        QProcess helper;
        helper.setProcessChannelMode(QProcess::MergedChannels);
        helper.start(QCoreApplication::applicationFilePath(),
                     {QStringLiteral("--recording-lock-helper"), directory.path(), helperUuid});
        const bool started = helper.waitForStarted(5000);
        const bool ready = started && helper.waitForReadyRead(5000);
        const QByteArray helperOutput = helper.readAll();
        if (!ready || !helperOutput.contains("READY")) {
            helper.kill();
            helper.waitForFinished(5000);
        }
        QVERIFY2(started && ready && helperOutput.contains("READY"), helperOutput.constData());

        const QStringList activeDeleted =
            RecordingFileTransaction::cleanupStaleTemporaryFiles(directory.path());
        const RecordingFileReservationResult competingReservation =
            RecordingFileTransaction::reserve(directory.path(), kLocalNow, QUuid(helperUuid));
        helper.kill();
        QVERIFY(helper.waitForFinished(5000));

        QVERIFY(activeDeleted.isEmpty());
        QVERIFY(!competingReservation.reservation.has_value());
        QVERIFY2(competingReservation.error.contains(QStringLiteral("lock"), Qt::CaseInsensitive),
                 qPrintable(competingReservation.error));
        const QStringList staleDeleted =
            RecordingFileTransaction::cleanupStaleTemporaryFiles(directory.path());
        QCOMPARE(staleDeleted.size(), 2);
        for (const QString &path : staleDeleted) {
            QVERIFY(QFileInfo(path).fileName().contains(helperId));
            QVERIFY(!QFileInfo::exists(path));
        }
        QVERIFY(!QFileInfo::exists(lockPath(directory.path(), helperId)));
    }

    void cleanupPreservesLiveLockThenReclaimsPrivateCrashFiles() {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const QString helperId = QStringLiteral("ffffffffffffffffffffffffffffffff");
        const QString helperUuid = QStringLiteral("ffffffff-ffff-ffff-ffff-ffffffffffff");
        QProcess helper;
        helper.setProcessChannelMode(QProcess::MergedChannels);
        helper.start(QCoreApplication::applicationFilePath(),
                     {QStringLiteral("--recording-lock-helper"), directory.path(), helperUuid});
        const bool started = helper.waitForStarted(5000);
        const bool ready = started && helper.waitForReadyRead(5000);
        const QByteArray helperOutput = helper.readAll();
        if (!ready || !helperOutput.contains("READY")) {
            helper.kill();
            helper.waitForFinished(5000);
        }
        QVERIFY2(started && ready && helperOutput.contains("READY"), helperOutput.constData());

        const QString exactLock = lockPath(directory.path(), helperId);
        const QString nearLock = directory.filePath(QStringLiteral(
            ".airplay-recording-gggggggggggggggggggggggggggggggg.lock"));
        const QString suffixedLock = exactLock + QStringLiteral(".bak");
        writeBytes(nearLock, "near lock");
        writeBytes(suffixedLock, "suffixed lock");

        const QStringList liveDeleted =
            RecordingFileTransaction::cleanupStaleTemporaryFiles(directory.path());
        const bool liveLockRemained = QFileInfo::exists(exactLock);
        helper.kill();
        QVERIFY(helper.waitForFinished(5000));

        const QStringList orphanDeleted =
            RecordingFileTransaction::cleanupStaleTemporaryFiles(directory.path());

        QVERIFY(liveDeleted.isEmpty());
        QVERIFY(liveLockRemained);
        QCOMPARE(orphanDeleted.size(), 2);
        for (const QString &path : orphanDeleted) {
            QVERIFY(QFileInfo(path).fileName().contains(helperId));
            QVERIFY(!QFileInfo::exists(path));
        }
        QVERIFY(!QFileInfo::exists(exactLock));
        QCOMPARE(readBytes(nearLock), QByteArray("near lock"));
        QCOMPARE(readBytes(suffixedLock), QByteArray("suffixed lock"));
    }
};

int main(int argc, char **argv) {
    QCoreApplication application(argc, argv);
    const QStringList arguments = application.arguments();
    if (arguments.size() == 4 && arguments.at(1) == QStringLiteral("--recording-lock-helper")) {
        const RecordingFileReservationResult result = RecordingFileTransaction::reserve(
            arguments.at(2), QDateTime::currentDateTime(), QUuid(arguments.at(3)));
        QTextStream output(stdout);
        if (!result.reservation.has_value()) {
            output << "ERROR: " << result.error << Qt::endl;
            return 2;
        }
        output << "READY" << Qt::endl;
        return application.exec();
    }
    RecordingFileTransactionTest test;
    return QTest::qExec(&test, argc, argv);
}
#include "RecordingFileTransactionTest.moc"

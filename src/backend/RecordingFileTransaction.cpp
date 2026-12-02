#include "backend/RecordingFileTransaction.h"
#include "platform/FileSystemPath.h"

#include <QDir>
#include <QHash>
#include <QFile>
#include <QFileInfo>
#include <QLockFile>
#include <QMap>
#include <QMutex>
#include <QMutexLocker>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QSet>
#include <QSharedPointer>
#include <QStandardPaths>
#include <QTemporaryDir>

#include <cstddef>
#include <cstring>
#include <string>
#include <vector>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <aclapi.h>
#endif

namespace {

QMutex &lockRegistryMutex() {
    static QMutex mutex;
    return mutex;
}

QHash<QString, QSharedPointer<QLockFile>> &lockRegistry() {
    static QHash<QString, QSharedPointer<QLockFile>> registry;
    return registry;
}

QSet<QString> &claimedAudioRegistry() {
    static QSet<QString> registry;
    return registry;
}

QString normalizedLockKey(const QString &path) {
    QString key = FileSystemPath::absolute(path);
#ifdef Q_OS_WIN
    key = key.toLower();
#endif
    return key;
}

QString lockPath(const QString &directory, const QString &id) {
    return QDir(directory).filePath(QStringLiteral(".airplay-recording-%1.lock").arg(id));
}

void configureLock(QLockFile *lock) {
    // Never expire a live long-running recording based on file age. QLockFile
    // still identifies locks whose owning PID no longer exists as stale.
    lock->setStaleLockTime(0);
}

void warnIfLockFileRemains(const QString &path) {
    if (QFileInfo::exists(FileSystemPath::forIo(path))) {
        qWarning().noquote() << QStringLiteral("Could not remove recording lock file: %1").arg(path);
    }
}

bool acquireReservationLock(const QString &path, QString *error) {
    const QString key = normalizedLockKey(path);
    QMutexLocker guard(&lockRegistryMutex());
    if (lockRegistry().contains(key)) {
        *error = QStringLiteral("Recording transaction is already active: \"%1\"").arg(path);
        return false;
    }
    auto lock = QSharedPointer<QLockFile>::create(FileSystemPath::forIo(path));
    configureLock(lock.data());
    if (!lock->tryLock(0)) {
        *error = QStringLiteral("Could not acquire recording transaction lock \"%1\" (error %2)")
                     .arg(path)
                     .arg(static_cast<int>(lock->error()));
        return false;
    }
    lockRegistry().insert(key, lock);
    return true;
}

QString releaseReservationLockLocked(const QString &path) {
    if (path.isEmpty()) return {};
    const auto lock = lockRegistry().take(normalizedLockKey(path));
    if (!lock) return {};
    lock->unlock();
    if (QFileInfo::exists(FileSystemPath::forIo(path))) {
        return QStringLiteral("recording lock cleanup failed; lock file remains: %1").arg(path);
    }
    return {};
}

QString releaseReservationLock(const QString &path) {
    QMutexLocker guard(&lockRegistryMutex());
    return releaseReservationLockLocked(path);
}

const QRegularExpression &temporaryFilePattern() {
    static const QRegularExpression pattern(QStringLiteral(
        R"(^\.airplay-recording-([0-9a-f]{32})\.(?:video\.mkv|audio\.mka|mp4)\.part$)"));
    return pattern;
}

const QRegularExpression &lockFilePattern() {
    static const QRegularExpression pattern(QStringLiteral(
        R"(^\.airplay-recording-([0-9a-f]{32})\.lock$)"));
    return pattern;
}

const QRegularExpression &optionalAudioFilePattern() {
    static const QRegularExpression pattern(QStringLiteral(
        R"(^\.airplay-recording-([0-9a-f]{32})\.audio\.mka\.part$)"));
    return pattern;
}

const QRegularExpression &stagingDirectoryPattern() {
    static const QRegularExpression pattern(QStringLiteral(
        R"(^\.airplay-recording-([0-9a-f]{32})-[A-Za-z0-9]{6}$)"));
    return pattern;
}

QString privateStagingRootPath() {
    // GStreamer reopens spool names, so they must never live in the selected
    // output directory when another local principal can modify that directory.
    const QString appData =
        QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    if (appData.isEmpty()) return {};
    return FileSystemPath::absolute(
        QDir(appData).filePath(QStringLiteral("recording-spool")));
}

#ifdef Q_OS_WIN
bool securePrivateDirectory(const QString &path, QString *error) {
    const QString ioPath = FileSystemPath::forIo(path);
    if (ioPath.isEmpty()) {
        *error = QStringLiteral("Unsupported private recording staging path: \"%1\"")
                     .arg(path);
        return false;
    }
    const std::wstring nativePath = ioPath.toStdWString();
    HANDLE directory = CreateFileW(
        nativePath.c_str(), READ_CONTROL | WRITE_DAC | FILE_READ_ATTRIBUTES,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
        FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (directory == INVALID_HANDLE_VALUE) {
        *error = QStringLiteral("Could not open private recording staging directory \"%1\" (Windows error %2)")
                     .arg(path)
                     .arg(GetLastError());
        return false;
    }

    FILE_ATTRIBUTE_TAG_INFO tagInfo{};
    if (!GetFileInformationByHandleEx(
            directory, FileAttributeTagInfo, &tagInfo, sizeof(tagInfo)) ||
        !(tagInfo.FileAttributes & FILE_ATTRIBUTE_DIRECTORY) ||
        (tagInfo.FileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) {
        const DWORD nativeError = GetLastError();
        CloseHandle(directory);
        *error = QStringLiteral("Private recording staging path is not a direct directory: \"%1\" (Windows error %2)")
                     .arg(path)
                     .arg(nativeError);
        return false;
    }

    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) {
        const DWORD nativeError = GetLastError();
        CloseHandle(directory);
        *error = QStringLiteral("Could not read the recording process identity (Windows error %1)")
                     .arg(nativeError);
        return false;
    }
    DWORD tokenBytes = 0;
    GetTokenInformation(token, TokenUser, nullptr, 0, &tokenBytes);
    QByteArray tokenStorage(static_cast<qsizetype>(tokenBytes), '\0');
    if (tokenBytes == 0 ||
        !GetTokenInformation(token, TokenUser, tokenStorage.data(), tokenBytes, &tokenBytes)) {
        const DWORD nativeError = GetLastError();
        CloseHandle(token);
        CloseHandle(directory);
        *error = QStringLiteral("Could not resolve the recording process identity (Windows error %1)")
                     .arg(nativeError);
        return false;
    }

    auto *tokenUser = reinterpret_cast<TOKEN_USER *>(tokenStorage.data());
    EXPLICIT_ACCESSW access{};
    access.grfAccessPermissions = FILE_ALL_ACCESS;
    access.grfAccessMode = SET_ACCESS;
    access.grfInheritance = SUB_CONTAINERS_AND_OBJECTS_INHERIT;
    access.Trustee.TrusteeForm = TRUSTEE_IS_SID;
    access.Trustee.TrusteeType = TRUSTEE_IS_USER;
    access.Trustee.ptstrName = static_cast<LPWSTR>(tokenUser->User.Sid);
    PACL ownerOnlyAcl = nullptr;
    const DWORD aclError = SetEntriesInAclW(1, &access, nullptr, &ownerOnlyAcl);
    DWORD securityError = aclError;
    if (aclError == ERROR_SUCCESS) {
        securityError = SetSecurityInfo(
            directory, SE_FILE_OBJECT,
            DACL_SECURITY_INFORMATION | PROTECTED_DACL_SECURITY_INFORMATION,
            nullptr, nullptr, ownerOnlyAcl, nullptr);
    }
    if (ownerOnlyAcl) LocalFree(ownerOnlyAcl);
    CloseHandle(token);
    CloseHandle(directory);
    if (securityError != ERROR_SUCCESS) {
        *error = QStringLiteral("Could not restrict private recording staging directory \"%1\" (Windows error %2)")
                     .arg(path)
                     .arg(securityError);
        return false;
    }
    return true;
}
#endif

QString preparePrivateStagingRoot(QString *error) {
    const QString root = privateStagingRootPath();
    if (root.isEmpty()) {
        *error = QStringLiteral("No private local application-data directory is available for recording staging");
        return {};
    }
    if (!QDir().mkpath(FileSystemPath::forIo(root))) {
        *error = QStringLiteral("Could not create private recording staging root \"%1\"")
                     .arg(root);
        return {};
    }
#ifdef Q_OS_WIN
    if (!securePrivateDirectory(root, error)) return {};
#endif
    return root;
}

QStringList reservationLockPaths(const RecordingFileReservation &reservation) {
    QString id;
    for (const QString &path : {reservation.videoSpoolPath, reservation.audioSpoolPath,
                                reservation.temporaryMp4Path}) {
        const QRegularExpressionMatch match =
            temporaryFilePattern().match(QFileInfo(path).fileName());
        if (match.hasMatch()) {
            id = match.captured(1);
            break;
        }
    }
    if (id.isEmpty()) return {};
    QStringList paths{lockPath(QFileInfo(reservation.videoSpoolPath).absolutePath(), id)};
    paths.append(reservation.outputLockPath.isEmpty()
                     ? lockPath(QFileInfo(reservation.finalPath).absolutePath(), id)
                     : reservation.outputLockPath);
    paths.removeDuplicates();
    return paths;
}

QString releaseReservationLocksLocked(const RecordingFileReservation &reservation) {
    QStringList errors;
    for (const QString &path : reservationLockPaths(reservation)) {
        const QString lockError = releaseReservationLockLocked(path);
        if (!lockError.isEmpty()) errors.append(lockError);
    }
    return errors.join(QStringLiteral("; "));
}

void removePrivateStagingDirectoryIfEmpty(const RecordingFileReservation &reservation) {
    const QFileInfo videoInfo(FileSystemPath::forIo(reservation.videoSpoolPath));
    const QString stagingPath = FileSystemPath::absolute(videoInfo.absolutePath());
    const QString root = privateStagingRootPath();
    if (root.isEmpty() || QFileInfo(stagingPath).absolutePath() != root ||
        !stagingDirectoryPattern().match(QFileInfo(stagingPath).fileName()).hasMatch()) {
        return;
    }
    QDir(root).rmdir(QFileInfo(stagingPath).fileName());
}

bool isPrivateStagingFile(const QString &path) {
    const QFileInfo fileInfo(FileSystemPath::forIo(path));
    const QFileInfo stagingInfo(fileInfo.absolutePath());
    const QString root = privateStagingRootPath();
    return !root.isEmpty() && stagingInfo.absolutePath() == root &&
           stagingDirectoryPattern().match(stagingInfo.fileName()).hasMatch();
}

void removePrivateStagingEntry(const QString &path) {
    if (!isPrivateStagingFile(path)) return;
    const QFileInfo entryInfo(FileSystemPath::forIo(path));
    if (entryInfo.isDir() && !entryInfo.isSymLink()) {
        QDir(entryInfo.absolutePath()).rmdir(entryInfo.fileName());
        return;
    }
    if (entryInfo.exists() || entryInfo.isSymLink()) {
        QFile::remove(FileSystemPath::forIo(path));
    }
}

unsigned long hideFile(const QString &path) {
#ifdef Q_OS_WIN
    const std::wstring nativePath = FileSystemPath::forIo(path).toStdWString();
    const DWORD attributes = GetFileAttributesW(nativePath.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES ||
        !SetFileAttributesW(nativePath.c_str(), attributes | FILE_ATTRIBUTE_HIDDEN)) {
        return GetLastError();
    }
#else
    Q_UNUSED(path);
#endif
    return 0;
}

QString hideReservationLock(const QString &path) {
    const auto error = hideFile(path);
    if (!error) return {};
    return QStringLiteral("Could not hide recording transaction lock \"%1\" (Windows error %2)")
        .arg(path)
        .arg(error);
}

struct TemporaryFileCreationResult {
    bool ownedFileRemains = false;
    bool hideFailed = false;
    QString error;
};

TemporaryFileCreationResult createTemporaryFile(
    const QString &path, const std::function<unsigned long(const QString &)> &hide) {
    QFile file(FileSystemPath::forIo(path));
    if (!file.open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
        return {false, false,
                QStringLiteral("Could not exclusively create temporary recording file \"%1\": %2")
                    .arg(path, file.errorString())};
    }
    file.close();

    if (const auto error = hide(path)) {
        const bool removed = QFile::remove(FileSystemPath::forIo(path));
        return {!removed, true,
                QStringLiteral("Could not hide temporary recording file \"%1\" (Windows error %2)")
                    .arg(path)
                    .arg(error)};
    }
    return {true, false, {}};
}

void removeExistingFile(const QString &path) {
    const QFileInfo info(FileSystemPath::forIo(path));
    if (info.exists() || info.isSymLink()) QFile::remove(FileSystemPath::forIo(path));
}

QString finalRecordingPath(const QDir &directory, const QDateTime &localNow) {
    const QString stem = QStringLiteral("AirPlay Recording %1")
                             .arg(localNow.toString(QStringLiteral("yyyy-MM-dd HH-mm-ss")));
    QString candidate = directory.filePath(stem + QStringLiteral(".mp4"));
    for (int suffix = 2;; ++suffix) {
        const QFileInfo candidateInfo(FileSystemPath::forIo(candidate));
        if (!candidateInfo.exists() && !candidateInfo.isSymLink()) break;
        candidate = directory.filePath(
            QStringLiteral("%1-%2.mp4").arg(stem).arg(suffix));
    }
    return QDir::cleanPath(candidate);
}

#ifdef Q_OS_WIN
DWORD copyRecordingToHandle(HANDLE source, HANDLE destination) {
    QByteArray buffer(256 * 1024, Qt::Uninitialized);
    for (;;) {
        DWORD bytesRead = 0;
        if (!ReadFile(source, buffer.data(), static_cast<DWORD>(buffer.size()),
                      &bytesRead, nullptr)) {
            return GetLastError();
        }
        if (bytesRead == 0) return ERROR_SUCCESS;
        DWORD bytesWritten = 0;
        if (!WriteFile(destination, buffer.constData(), bytesRead, &bytesWritten, nullptr)) {
            return GetLastError();
        }
        if (bytesWritten != bytesRead) return ERROR_WRITE_FAULT;
    }
}

DWORD renameOwnedRecording(HANDLE recording, const std::wstring &finalPath) {
    const auto nameBytes = finalPath.size() * sizeof(wchar_t);
    std::vector<unsigned char> buffer(offsetof(FILE_RENAME_INFO, FileName) +
                                      nameBytes + sizeof(wchar_t));
    auto *rename = reinterpret_cast<FILE_RENAME_INFO *>(buffer.data());
    rename->ReplaceIfExists = FALSE;
    rename->RootDirectory = nullptr;
    rename->FileNameLength = static_cast<DWORD>(nameBytes);
    std::memcpy(rename->FileName, finalPath.data(), nameBytes);
    if (!SetFileInformationByHandle(recording, FileRenameInfo, rename,
                                    static_cast<DWORD>(buffer.size()))) {
        return GetLastError();
    }
    return ERROR_SUCCESS;
}

QString publicationStagePath(const QString &temporaryPath, const QString &finalPath) {
    // The output transaction lock protects this name from stale-part cleanup.
    return QDir(QFileInfo(finalPath).absolutePath()).filePath(QFileInfo(temporaryPath).fileName());
}

class RecordingDacl {
public:
    RecordingDacl() = default;
    Q_DISABLE_COPY_MOVE(RecordingDacl)
    ~RecordingDacl() { if (m_descriptor) LocalFree(m_descriptor); }

    DWORD read(HANDLE file) {
        const DWORD error = GetSecurityInfo(file, SE_FILE_OBJECT, DACL_SECURITY_INFORMATION,
                                            nullptr, nullptr, &m_acl, nullptr, &m_descriptor);
        if (error != ERROR_SUCCESS) return error;
        if (!m_acl) return ERROR_INVALID_ACL;
        DWORD revision = 0;
        if (!GetSecurityDescriptorControl(m_descriptor, &m_control, &revision)) {
            return GetLastError();
        }
        return ERROR_SUCCESS;
    }

    DWORD apply(HANDLE file, bool protect = false) const {
        const SECURITY_INFORMATION inheritance = (protect || (m_control & SE_DACL_PROTECTED))
            ? PROTECTED_DACL_SECURITY_INFORMATION : UNPROTECTED_DACL_SECURITY_INFORMATION;
        return SetSecurityInfo(file, SE_FILE_OBJECT, DACL_SECURITY_INFORMATION | inheritance,
                               nullptr, nullptr, m_acl, nullptr);
    }

private:
    PACL m_acl = nullptr;
    PSECURITY_DESCRIPTOR m_descriptor = nullptr;
    SECURITY_DESCRIPTOR_CONTROL m_control = 0;
};

DWORD readDestinationDacl(const QString &stagePath, RecordingDacl *destinationDacl) {
    const QString templatePath = QDir(QFileInfo(stagePath).absolutePath()).filePath(
        QStringLiteral(".airplay-recording-acl-%1.tmp").arg(QUuid::createUuid().toString(QUuid::Id128)));
    const std::wstring nativeTemplate = FileSystemPath::forIo(templatePath).toStdWString();
    const HANDLE file = CreateFileW(nativeTemplate.c_str(), READ_CONTROL | DELETE, 0, nullptr,
                                   CREATE_NEW, FILE_ATTRIBUTE_HIDDEN | FILE_FLAG_DELETE_ON_CLOSE,
                                   nullptr);
    if (file == INVALID_HANDLE_VALUE) return GetLastError();
    const auto closeFile = qScopeGuard([&] { CloseHandle(file); });
    return destinationDacl->read(file);
}

DWORD setRecordingAttributes(HANDLE recording, DWORD attributes) {
    FILE_BASIC_INFO info{};
    info.FileAttributes = attributes ? attributes : FILE_ATTRIBUTE_NORMAL;
    if (!SetFileInformationByHandle(recording, FileBasicInfo, &info, sizeof(info))) {
        return GetLastError();
    }
    return ERROR_SUCCESS;
}

QString publishOnSameVolume(const std::wstring &nativeTemporary, const QString &stagePath,
                            const QString &finalPath, const std::wstring &nativeFinal,
                            bool *differentVolume) {
    const auto commitError = [&](const QString &operation, DWORD error) {
        return QStringLiteral("Could not commit recording to \"%1\": %2 (Windows error %3)")
            .arg(finalPath, operation).arg(error);
    };
    const HANDLE source = CreateFileW(nativeTemporary.c_str(),
                                     DELETE | READ_CONTROL | WRITE_DAC |
                                         FILE_READ_ATTRIBUTES | FILE_WRITE_ATTRIBUTES,
                                     0, nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (source == INVALID_HANDLE_VALUE) {
        return commitError(QStringLiteral("open the completed private recording"), GetLastError());
    }
    const auto closeSource = qScopeGuard([&] { CloseHandle(source); });
    FILE_ATTRIBUTE_TAG_INFO sourceInfo{};
    if (!GetFileInformationByHandleEx(source, FileAttributeTagInfo, &sourceInfo, sizeof(sourceInfo))) {
        return commitError(QStringLiteral("inspect the completed private recording"), GetLastError());
    }
    if (sourceInfo.FileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) {
        return commitError(QStringLiteral("the completed private recording is not a regular file"),
                           ERROR_FILE_INVALID);
    }
    RecordingDacl privateDacl;
    if (const DWORD error = privateDacl.read(source); error != ERROR_SUCCESS) {
        return commitError(QStringLiteral("read the private recording permissions"), error);
    }

    const DWORD stageError = renameOwnedRecording(source, FileSystemPath::forIo(stagePath).toStdWString());
    if (stageError == ERROR_NOT_SAME_DEVICE) {
        *differentVolume = true;
        return {};
    }
    if (stageError != ERROR_SUCCESS) {
        return commitError(QStringLiteral("move to publication stage \"%1\"").arg(stagePath),
                           stageError);
    }

    // Change access only after moving out of private staging, while retaining the file.
    // Restore private access before moving the object back on any publication failure.
    bool destinationDaclAttempted = false;
    bool attributesChanged = false;
    const auto rollback = [&](QString error) {
        if (attributesChanged) {
            const DWORD attributeError = setRecordingAttributes(source, sourceInfo.FileAttributes);
            if (attributeError != ERROR_SUCCESS) {
                error += QStringLiteral("; could not restore private recording attributes (Windows error %1)")
                    .arg(attributeError);
            }
        }
        if (destinationDaclAttempted) {
            // Windows recalculates an unprotected DACL against the current parent.
            // Seal access here, then restore inheritance under the private parent.
            const DWORD aclError = privateDacl.apply(source, true);
            if (aclError != ERROR_SUCCESS) {
                return error + QStringLiteral("; could not restore private permissions on stage \"%1\" (Windows error %2)")
                    .arg(stagePath).arg(aclError);
            }
        }
        const DWORD moveError = renameOwnedRecording(source, nativeTemporary);
        if (moveError != ERROR_SUCCESS) {
            error += QStringLiteral("; could not move stage \"%1\" back to private staging (Windows error %2)")
                .arg(stagePath).arg(moveError);
            return error;
        }
        if (destinationDaclAttempted) {
            const DWORD aclError = privateDacl.apply(source);
            if (aclError != ERROR_SUCCESS) {
                error += QStringLiteral("; could not restore private recording inheritance (Windows error %1)")
                    .arg(aclError);
            }
        }
        return error;
    };

    RecordingDacl destinationDacl;
    if (const DWORD error = readDestinationDacl(stagePath, &destinationDacl); error != ERROR_SUCCESS) {
        return rollback(commitError(QStringLiteral("read inherited output permissions"), error));
    }
    destinationDaclAttempted = true;
    if (const DWORD error = destinationDacl.apply(source); error != ERROR_SUCCESS) {
        return rollback(commitError(QStringLiteral("apply inherited output permissions"), error));
    }

    if (sourceInfo.FileAttributes & FILE_ATTRIBUTE_HIDDEN) {
        const DWORD error = setRecordingAttributes(source, sourceInfo.FileAttributes & ~FILE_ATTRIBUTE_HIDDEN);
        if (error != ERROR_SUCCESS) {
            return rollback(commitError(QStringLiteral("make the recording visible"), error));
        }
        attributesChanged = true;
    }
    const DWORD renameError = renameOwnedRecording(source, nativeFinal);
    if (renameError != ERROR_SUCCESS) {
        return rollback(commitError(QStringLiteral("publish the completed recording"), renameError));
    }
    return {};
}

QString publishAcrossVolumes(const QString &temporaryPath, const std::wstring &nativeTemporary,
                             const QString &finalPath, const std::wstring &nativeFinal) {
    const QString stagePath = publicationStagePath(temporaryPath, finalPath);
    const std::wstring nativeStage = FileSystemPath::forIo(stagePath).toStdWString();
    const HANDLE stage = CreateFileW(nativeStage.c_str(), GENERIC_WRITE | DELETE, 0, nullptr,
                                    CREATE_NEW, FILE_ATTRIBUTE_HIDDEN, nullptr);
    if (stage == INVALID_HANDLE_VALUE) {
        return QStringLiteral("Could not create recording publication stage \"%1\" (Windows error %2)")
            .arg(stagePath)
            .arg(GetLastError());
    }
    const auto closeStage = qScopeGuard([&] { CloseHandle(stage); });

    bool published = false;
    // Keep the actual file object open until publication or rollback completes.
    const auto removeUnpublishedStage = qScopeGuard([&] {
        if (published) return;
        FILE_DISPOSITION_INFO disposition{TRUE};
        if (!SetFileInformationByHandle(stage, FileDispositionInfo, &disposition,
                                        sizeof(disposition))) {
            qWarning().noquote()
                << QStringLiteral("Could not remove unpublished recording stage \"%1\" (Windows error %2)")
                       .arg(stagePath)
                       .arg(GetLastError());
        }
    });

    const auto copy = [&] {
        const HANDLE source = CreateFileW(nativeTemporary.c_str(), GENERIC_READ, FILE_SHARE_READ,
                                          nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
        if (source == INVALID_HANDLE_VALUE) return GetLastError();
        const auto closeSource = qScopeGuard([&] { CloseHandle(source); });
        return copyRecordingToHandle(source, stage);
    };
    const DWORD copyError = copy();
    if (copyError != ERROR_SUCCESS) {
        return QStringLiteral("Could not copy recording into publication stage \"%1\" (Windows error %2)")
            .arg(stagePath)
            .arg(copyError);
    }

    const DWORD attributeError = setRecordingAttributes(stage, FILE_ATTRIBUTE_ARCHIVE);
    if (attributeError != ERROR_SUCCESS || !FlushFileBuffers(stage)) {
        return QStringLiteral("Could not flush completed recording publication stage \"%1\" (Windows error %2)")
            .arg(stagePath)
            .arg(attributeError != ERROR_SUCCESS ? attributeError : GetLastError());
    }

    const DWORD renameError = renameOwnedRecording(stage, nativeFinal);
    if (renameError != ERROR_SUCCESS) {
        return QStringLiteral("Could not commit recording to \"%1\" (Windows error %2)")
            .arg(finalPath)
            .arg(renameError);
    }
    published = true;
    if (!DeleteFileW(nativeTemporary.c_str())) {
        qWarning().noquote()
            << QStringLiteral("Committed recording but could not remove private staging copy: %1 (Windows error %2)")
                   .arg(temporaryPath)
                   .arg(GetLastError());
    }
    return {};
}
#endif

QString publishTemporaryFile(const QString &temporaryPath, const QString &finalPath,
                             const std::function<unsigned long()> &move) {
#ifdef Q_OS_WIN
    const std::wstring nativeTemporary =
        FileSystemPath::forIo(temporaryPath).toStdWString();
    const std::wstring nativeFinal = FileSystemPath::forIo(finalPath).toStdWString();
    if (nativeTemporary.empty() || nativeFinal.empty()) {
        return QStringLiteral("Could not commit recording to unsupported path \"%1\"")
            .arg(finalPath);
    }
    const DWORD moveError = move ? move() : ERROR_SUCCESS;
    if (moveError != ERROR_SUCCESS && moveError != ERROR_NOT_SAME_DEVICE) {
        return QStringLiteral("Could not commit recording to \"%1\" (Windows error %2)")
            .arg(finalPath)
            .arg(moveError);
    }
    bool differentVolume = moveError == ERROR_NOT_SAME_DEVICE;
    if (!differentVolume) {
        const QString error = publishOnSameVolume(nativeTemporary,
            publicationStagePath(temporaryPath, finalPath), finalPath, nativeFinal, &differentVolume);
        if (!differentVolume) return error;
    }
    return publishAcrossVolumes(temporaryPath, nativeTemporary, finalPath, nativeFinal);
#else
    Q_UNUSED(move);
    QFile temporary(FileSystemPath::forIo(temporaryPath));
    if (temporary.rename(FileSystemPath::forIo(finalPath))) return {};
    return QStringLiteral("Could not commit recording to \"%1\": %2")
        .arg(finalPath, temporary.errorString());
#endif
}

QStringList cleanupStalePrivateStagingFiles() {
    QStringList deleted;
    const QString root = privateStagingRootPath();
    if (root.isEmpty() || !QFileInfo::exists(FileSystemPath::forIo(root))) return deleted;
#ifdef Q_OS_WIN
    QString securityError;
    if (!securePrivateDirectory(root, &securityError)) {
        qWarning().noquote() << securityError;
        return deleted;
    }
#endif
    const QFileInfoList stagingDirectories = QDir(FileSystemPath::forIo(root)).entryInfoList(
        QDir::Dirs | QDir::Hidden | QDir::NoDotAndDotDot, QDir::Name);
    for (const QFileInfo &stagingInfo : stagingDirectories) {
        const QRegularExpressionMatch stagingMatch =
            stagingDirectoryPattern().match(stagingInfo.fileName());
        if (!stagingMatch.hasMatch() || stagingInfo.isSymLink()) continue;
#ifdef Q_OS_WIN
        QString stagingSecurityError;
        if (!securePrivateDirectory(stagingInfo.absoluteFilePath(), &stagingSecurityError)) {
            qWarning().noquote() << stagingSecurityError;
            continue;
        }
#endif
        const QString transactionLockPath =
            lockPath(stagingInfo.absoluteFilePath(), stagingMatch.captured(1));
        {
            QMutexLocker registryGuard(&lockRegistryMutex());
            if (lockRegistry().contains(normalizedLockKey(transactionLockPath))) continue;
        }
        QLockFile lock(FileSystemPath::forIo(transactionLockPath));
        configureLock(&lock);
        if (!lock.tryLock(0)) continue;
        const QFileInfoList entries = QDir(stagingInfo.absoluteFilePath()).entryInfoList(
            QDir::Files | QDir::Hidden | QDir::NoDotAndDotDot, QDir::Name);
        for (const QFileInfo &entry : entries) {
            const QRegularExpressionMatch temporaryMatch =
                temporaryFilePattern().match(entry.fileName());
            if (!entry.isSymLink() && entry.isFile() && temporaryMatch.hasMatch() &&
                temporaryMatch.captured(1) == stagingMatch.captured(1) &&
                QFile::remove(FileSystemPath::forIo(entry.absoluteFilePath()))) {
                deleted.append(FileSystemPath::absolute(entry.absoluteFilePath()));
            }
        }
        lock.unlock();
        warnIfLockFileRemains(transactionLockPath);
        QDir(root).rmdir(stagingInfo.fileName());
    }
    return deleted;
}

} // namespace

RecordingFileReservationResult RecordingFileTransaction::reserve(
    const QString &directory, const QDateTime &localNow, const QUuid &uuid) {
    return reserveWithFileHider(directory, localNow, uuid, hideFile);
}

RecordingFileReservationResult RecordingFileTransaction::reserveWithFileHider(
    const QString &directory, const QDateTime &localNow, const QUuid &uuid, const FileHider &hide) {
    if (directory.trimmed().isEmpty()) {
        return {{}, QStringLiteral("Recording output directory is empty")};
    }
    const QString outputPath = FileSystemPath::absolute(directory);
    if (outputPath.isEmpty()) {
        return {{}, QStringLiteral("Unsupported recording output directory: \"%1\"").arg(directory)};
    }
    if (!QDir().mkpath(FileSystemPath::forIo(outputPath)) || !QFileInfo(FileSystemPath::forIo(outputPath)).isDir()) {
        return {{}, QStringLiteral("Could not create recording output directory \"%1\"")
                        .arg(outputPath)};
    }

    const QDir outputDirectory(outputPath);
    const QString id = uuid.toString(QUuid::Id128).toLower();
    const QString outputLockPath = lockPath(outputPath, id);
    QString lockError;
    if (!acquireReservationLock(outputLockPath, &lockError)) return {{}, lockError};

    QString stagingError;
    const QString stagingRoot = preparePrivateStagingRoot(&stagingError);
    if (stagingRoot.isEmpty()) {
        const QString lockCleanupError = releaseReservationLock(outputLockPath);
        if (!lockCleanupError.isEmpty()) stagingError += QStringLiteral("; ") + lockCleanupError;
        return {{}, stagingError};
    }
    QTemporaryDir stagingDirectory(
        QDir(stagingRoot).filePath(
            QStringLiteral(".airplay-recording-%1-XXXXXX").arg(id)));
    if (!stagingDirectory.isValid()) {
        QString error = QStringLiteral("Could not create private recording staging directory: %1")
                            .arg(stagingDirectory.errorString());
        const QString lockCleanupError = releaseReservationLock(outputLockPath);
        if (!lockCleanupError.isEmpty()) error += QStringLiteral("; ") + lockCleanupError;
        return {{}, error};
    }
    const QString stagingPath = FileSystemPath::absolute(stagingDirectory.path());
#ifdef Q_OS_WIN
    if (!securePrivateDirectory(stagingPath, &stagingError)) {
        const QString lockCleanupError = releaseReservationLock(outputLockPath);
        if (!lockCleanupError.isEmpty()) stagingError += QStringLiteral("; ") + lockCleanupError;
        return {{}, stagingError};
    }
#endif
    stagingDirectory.setAutoRemove(false);
    const QString stagingLockPath = lockPath(stagingPath, id);
    if (!acquireReservationLock(stagingLockPath, &lockError)) {
        QDir(stagingRoot).rmdir(QFileInfo(stagingPath).fileName());
        const QString lockCleanupError = releaseReservationLock(outputLockPath);
        if (!lockCleanupError.isEmpty()) lockError += QStringLiteral("; ") + lockCleanupError;
        return {{}, lockError};
    }
    RecordingFileReservation reservation{
        QDir(stagingPath).filePath(
            QStringLiteral(".airplay-recording-%1.video.mkv.part").arg(id)),
        QDir(stagingPath).filePath(
            QStringLiteral(".airplay-recording-%1.audio.mka.part").arg(id)),
        QDir(stagingPath).filePath(
            QStringLiteral(".airplay-recording-%1.mp4.part").arg(id)),
        finalRecordingPath(outputDirectory, localNow),
        outputLockPath,
    };

    const QFileInfo optionalAudioInfo(FileSystemPath::forIo(reservation.audioSpoolPath));
    if (optionalAudioInfo.exists() || optionalAudioInfo.isSymLink()) {
        QString error = QStringLiteral("Optional audio spool path is already occupied: \"%1\"")
                            .arg(reservation.audioSpoolPath);
        const QString lockCleanupError = [&] {
            QMutexLocker guard(&lockRegistryMutex());
            return releaseReservationLocksLocked(reservation);
        }();
        if (!lockCleanupError.isEmpty()) error += QStringLiteral("; ") + lockCleanupError;
        removePrivateStagingDirectoryIfEmpty(reservation);
        return {{}, error};
    }

    QStringList created;
    for (const QString &path : {reservation.videoSpoolPath, reservation.temporaryMp4Path}) {
        const TemporaryFileCreationResult creation = createTemporaryFile(path, hide);
        if (!creation.error.isEmpty()) {
            if (creation.ownedFileRemains) created.append(path);
            QStringList cleanupFailures;
            for (const QString &createdPath : created) {
                const QFileInfo info(FileSystemPath::forIo(createdPath));
                if ((info.exists() || info.isSymLink()) && !QFile::remove(FileSystemPath::forIo(createdPath))) {
                    cleanupFailures.append(createdPath);
                }
            }
            QString error = creation.error;
            if (creation.hideFailed && cleanupFailures.isEmpty()) {
                error += QStringLiteral("; temporary file cleanup succeeded");
            } else if (!cleanupFailures.isEmpty()) {
                error += QStringLiteral("; temporary file cleanup also failed; owned temporary files remain: %1")
                             .arg(cleanupFailures.join(QStringLiteral(", ")));
            }
            const QString lockCleanupError = [&] {
                QMutexLocker guard(&lockRegistryMutex());
                return releaseReservationLocksLocked(reservation);
            }();
            if (!lockCleanupError.isEmpty()) error += QStringLiteral("; ") + lockCleanupError;
            removePrivateStagingDirectoryIfEmpty(reservation);
            return {{}, error};
        }
        created.append(path);
    }
    QString lockHideError;
    for (const QString &path : reservationLockPaths(reservation)) {
        lockHideError = hideReservationLock(path);
        if (!lockHideError.isEmpty()) break;
    }
    if (!lockHideError.isEmpty()) {
        QStringList cleanupFailures;
        for (const QString &createdPath : created) {
            if (QFileInfo::exists(FileSystemPath::forIo(createdPath)) && !QFile::remove(FileSystemPath::forIo(createdPath))) {
                cleanupFailures.append(createdPath);
            }
        }
        QString error = lockHideError;
        if (cleanupFailures.isEmpty()) {
            error += QStringLiteral("; temporary file cleanup succeeded");
        } else {
            error += QStringLiteral("; temporary file cleanup also failed; owned temporary files remain: %1")
                         .arg(cleanupFailures.join(QStringLiteral(", ")));
        }
        const QString lockCleanupError = [&] {
            QMutexLocker guard(&lockRegistryMutex());
            return releaseReservationLocksLocked(reservation);
        }();
        if (!lockCleanupError.isEmpty()) error += QStringLiteral("; ") + lockCleanupError;
        removePrivateStagingDirectoryIfEmpty(reservation);
        return {{}, error};
    }
    return {reservation, {}};
}

QString RecordingFileTransaction::claimOptionalAudioSpool(const QString &audioSpoolPath) {
    const QString logicalAudioPath = FileSystemPath::absolute(audioSpoolPath);
    if (logicalAudioPath.isEmpty()) {
        return QStringLiteral("Optional audio spool path is not a supported file-system path");
    }
    const QFileInfo audioInfo(FileSystemPath::forIo(logicalAudioPath));
    const QRegularExpressionMatch match =
        optionalAudioFilePattern().match(audioInfo.fileName());
    if (!match.hasMatch()) {
        return QStringLiteral("Optional audio spool path is not an exact recording audio path: \"%1\"")
            .arg(logicalAudioPath);
    }

    const QString audioKey = normalizedLockKey(logicalAudioPath);
    const QString transactionLockPath = lockPath(audioInfo.absolutePath(), match.captured(1));
    QMutexLocker guard(&lockRegistryMutex());
    if (!lockRegistry().contains(normalizedLockKey(transactionLockPath))) {
        return QStringLiteral("Optional audio spool requires a matching active reservation lock: \"%1\"")
            .arg(logicalAudioPath);
    }
    if (claimedAudioRegistry().contains(audioKey)) {
        return QStringLiteral("Optional audio spool is already claimed: \"%1\"")
            .arg(logicalAudioPath);
    }

    const TemporaryFileCreationResult creation = createTemporaryFile(logicalAudioPath, hideFile);
    if (!creation.error.isEmpty()) {
        QString error = creation.error;
        if (creation.ownedFileRemains) {
            claimedAudioRegistry().insert(audioKey);
            error += QStringLiteral("; owned audio spool remains claimed for cleanup: %1")
                         .arg(logicalAudioPath);
        } else if (creation.hideFailed) {
            error += QStringLiteral("; temporary file cleanup succeeded");
        }
        return error;
    }

    claimedAudioRegistry().insert(audioKey);
    return {};
}

QString RecordingFileTransaction::commit(const RecordingFileReservation &reservation) {
    return commitWithFileMover(reservation, {});
}

QString RecordingFileTransaction::commitWithFileMover(const RecordingFileReservation &reservation,
                                                      const FileMover &move) {
    const QFileInfo mp4Info(FileSystemPath::forIo(reservation.temporaryMp4Path));
    if (mp4Info.isSymLink() || (mp4Info.exists() && !mp4Info.isFile())) {
        return QStringLiteral("Temporary MP4 result is not a regular file: \"%1\"")
            .arg(reservation.temporaryMp4Path);
    }
    if (!mp4Info.exists()) {
        return QStringLiteral("Temporary MP4 result is missing: \"%1\"")
            .arg(reservation.temporaryMp4Path);
    }
    if (mp4Info.size() <= 0) {
        return QStringLiteral("Temporary MP4 result is empty: \"%1\"")
            .arg(reservation.temporaryMp4Path);
    }
    const QFileInfo finalInfo(FileSystemPath::forIo(reservation.finalPath));
    if (finalInfo.exists() || finalInfo.isSymLink()) {
        return QStringLiteral("Final recording path already exists: \"%1\"")
            .arg(reservation.finalPath);
    }

    const QFileInfo videoInfo(FileSystemPath::forIo(reservation.videoSpoolPath));
    if ((videoInfo.exists() || videoInfo.isSymLink()) &&
        !QFile::remove(FileSystemPath::forIo(reservation.videoSpoolPath))) {
        return QStringLiteral("Temporary spool cleanup failed before commit: %1")
            .arg(reservation.videoSpoolPath);
    }

    QMutexLocker registryGuard(&lockRegistryMutex());
    const QString audioKey = normalizedLockKey(reservation.audioSpoolPath);
    const bool audioWasClaimed = claimedAudioRegistry().contains(audioKey);
    if (audioWasClaimed || isPrivateStagingFile(reservation.audioSpoolPath)) {
        const QFileInfo audioInfo(FileSystemPath::forIo(reservation.audioSpoolPath));
        if ((audioInfo.exists() || audioInfo.isSymLink()) &&
            !QFile::remove(FileSystemPath::forIo(reservation.audioSpoolPath))) {
            return QStringLiteral("Temporary spool cleanup failed before commit: %1")
                .arg(reservation.audioSpoolPath);
        }
        if (audioWasClaimed) claimedAudioRegistry().remove(audioKey);
    }

    const QString publicationError =
        publishTemporaryFile(reservation.temporaryMp4Path, reservation.finalPath, move);
    if (!publicationError.isEmpty()) return publicationError;
    const QString lockCleanupError = releaseReservationLocksLocked(reservation);
    if (!lockCleanupError.isEmpty()) qWarning().noquote() << lockCleanupError;
    registryGuard.unlock();
    removePrivateStagingDirectoryIfEmpty(reservation);
    return {};
}

void RecordingFileTransaction::discard(const RecordingFileReservation &reservation) {
    removeExistingFile(reservation.videoSpoolPath);
    removeExistingFile(reservation.temporaryMp4Path);
    QMutexLocker registryGuard(&lockRegistryMutex());
    const QString audioKey = normalizedLockKey(reservation.audioSpoolPath);
    if (claimedAudioRegistry().contains(audioKey)) {
        const QFileInfo audioInfo(FileSystemPath::forIo(reservation.audioSpoolPath));
        if ((audioInfo.exists() || audioInfo.isSymLink()) &&
            !QFile::remove(FileSystemPath::forIo(reservation.audioSpoolPath))) {
            qWarning().noquote()
                << QStringLiteral("Could not discard claimed optional audio spool: %1")
                       .arg(reservation.audioSpoolPath);
        }
        claimedAudioRegistry().remove(audioKey);
    } else if (isPrivateStagingFile(reservation.audioSpoolPath)) {
        removePrivateStagingEntry(reservation.audioSpoolPath);
    }
    const QString lockCleanupError = releaseReservationLocksLocked(reservation);
    if (!lockCleanupError.isEmpty()) qWarning().noquote() << lockCleanupError;
    registryGuard.unlock();
    removePrivateStagingDirectoryIfEmpty(reservation);
}

QStringList RecordingFileTransaction::cleanupStaleTemporaryFiles(const QString &directory) {
    if (directory.trimmed().isEmpty()) return {};
    const QString outputPath = FileSystemPath::absolute(directory);
    if (outputPath.isEmpty()) return {};
    const QDir outputDirectory(FileSystemPath::forIo(outputPath));
    QMap<QString, QStringList> pathsById;
    const QFileInfoList entries = outputDirectory.entryInfoList(
        QDir::Files | QDir::Hidden | QDir::NoDotAndDotDot, QDir::Name);
    for (const QFileInfo &entry : entries) {
        const QRegularExpressionMatch match = temporaryFilePattern().match(entry.fileName());
        if (!entry.isSymLink() && entry.isFile() && match.hasMatch()) {
            pathsById[match.captured(1)].append(FileSystemPath::absolute(entry.absoluteFilePath()));
            continue;
        }
        const QRegularExpressionMatch lockMatch = lockFilePattern().match(entry.fileName());
        if (!entry.isSymLink() && entry.isFile() && lockMatch.hasMatch()) {
            pathsById[lockMatch.captured(1)];
        }
    }

    QStringList deleted;
    for (auto group = pathsById.cbegin(); group != pathsById.cend(); ++group) {
        const QString transactionLockPath = lockPath(outputPath, group.key());
        QLockFile lock(FileSystemPath::forIo(transactionLockPath));
        configureLock(&lock);
        if (!lock.tryLock(0)) {
            if (lock.error() != QLockFile::LockFailedError) {
                qWarning().noquote()
                    << QStringLiteral("Could not inspect recording lock \"%1\" during stale cleanup (error %2)")
                           .arg(transactionLockPath)
                           .arg(static_cast<int>(lock.error()));
            }
            continue;
        }
        const QString lockHideError = hideReservationLock(transactionLockPath);
        if (!lockHideError.isEmpty()) qWarning().noquote() << lockHideError;
        for (const QString &path : group.value()) {
            if (QFile::remove(FileSystemPath::forIo(path))) {
                deleted.append(path);
            } else {
                qWarning().noquote()
                    << QStringLiteral("Could not remove stale recording temporary file: %1").arg(path);
            }
        }
        lock.unlock();
        warnIfLockFileRemains(transactionLockPath);
    }
    deleted.append(cleanupStalePrivateStagingFiles());
    deleted.sort();
    return deleted;
}

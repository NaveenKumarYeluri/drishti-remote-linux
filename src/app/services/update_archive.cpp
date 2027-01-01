#include "app/services/update_archive.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStringList>

#include <cstdint>

#include <zlib.h>

namespace drishti {

namespace {

constexpr int kBlockSize = 512;
constexpr qint64 kCopyBufferSize = 64 * 1024;

bool allZero(const char *data, int size)
{
    for (int i = 0; i < size; ++i) {
        if (data[i] != 0) {
            return false;
        }
    }
    return true;
}

QString cStringField(const char *field, int maxLength)
{
    int length = 0;
    while (length < maxLength && field[length] != '\0') {
        ++length;
    }
    return QString::fromUtf8(field, length);
}

bool parseOctalField(const char *field, int width, qint64 *value)
{
    if (width <= 0) {
        return false;
    }
    if (static_cast<unsigned char>(field[0]) & 0x80) {
        // GNU base-256 values are not needed by release bundles; reject them.
        return false;
    }
    int index = 0;
    while (index < width && (field[index] == ' ' || field[index] == '\0')) {
        ++index;
    }
    bool seenDigit = false;
    qint64 parsed = 0;
    for (; index < width; ++index) {
        const char ch = field[index];
        if (ch == '\0' || ch == ' ') {
            break;
        }
        if (ch < '0' || ch > '7') {
            return false;
        }
        seenDigit = true;
        if (parsed > (INT64_MAX - 7) / 8) {
            return false;
        }
        parsed = parsed * 8 + (ch - '0');
    }
    if (!seenDigit) {
        parsed = 0;
    }
    *value = parsed;
    return true;
}

bool verifyHeaderChecksum(const char *header)
{
    qint64 expected = 0;
    if (!parseOctalField(header + 148, 8, &expected)) {
        return false;
    }
    qint64 unsignedSum = 0;
    qint64 signedSum = 0;
    for (int i = 0; i < kBlockSize; ++i) {
        const signed char signedByte = header[i];
        const unsigned char unsignedByte = static_cast<unsigned char>(header[i]);
        unsignedSum += unsignedByte;
        signedSum += signedByte;
        if (i >= 148 && i < 156) {
            unsignedSum -= unsignedByte;
            unsignedSum += ' ';
            signedSum -= signedByte;
            signedSum += ' ';
        }
    }
    return expected == unsignedSum || expected == signedSum;
}

// Returns bytes read (0..maxBytes), or -1 on a gzip error.
int readUpTo(gzFile file, char *buffer, int maxBytes)
{
    int total = 0;
    while (total < maxBytes) {
        const int wanted = qMin(maxBytes - total, 1024 * 1024);
        const int got = gzread(file, buffer + total, static_cast<unsigned>(wanted));
        if (got < 0) {
            return -1;
        }
        if (got == 0) {
            break;
        }
        total += got;
    }
    return total;
}

bool readExact(gzFile file, char *buffer, qint64 count)
{
    qint64 total = 0;
    while (total < count) {
        const qint64 remaining = count - total;
        const int got = readUpTo(file, buffer + total, static_cast<int>(qMin<qint64>(remaining, 1024 * 1024)));
        if (got <= 0) {
            return false;
        }
        total += got;
    }
    return true;
}

bool skipExact(gzFile file, qint64 count)
{
    char scratch[8192];
    qint64 remaining = count;
    while (remaining > 0) {
        const int pass = static_cast<int>(qMin<qint64>(remaining, sizeof(scratch)));
        if (!readExact(file, scratch, pass)) {
            return false;
        }
        remaining -= pass;
    }
    return true;
}

QFileDevice::Permissions permissionsFromMode(qint64 mode, bool directory)
{
    qint64 bits = mode & 0777;
    if (directory) {
        bits |= 0700;
    } else {
        bits |= 0600;
    }
    QFileDevice::Permissions permissions;
    if (bits & 0400) permissions |= QFileDevice::ReadOwner;
    if (bits & 0200) permissions |= QFileDevice::WriteOwner;
    if (bits & 0100) permissions |= QFileDevice::ExeOwner;
    if (bits & 0040) permissions |= QFileDevice::ReadGroup;
    if (bits & 0020) permissions |= QFileDevice::WriteGroup;
    if (bits & 0010) permissions |= QFileDevice::ExeGroup;
    if (bits & 0004) permissions |= QFileDevice::ReadOther;
    if (bits & 0002) permissions |= QFileDevice::WriteOther;
    if (bits & 0001) permissions |= QFileDevice::ExeOther;
    return permissions;
}

bool normalizeArchivePath(const QString &rawName, bool directory, QString *relativePath)
{
    QString name = rawName;
    while (name.startsWith(QStringLiteral("./"))) {
        name.remove(0, 2);
    }
    while (directory && name.endsWith(QLatin1Char('/'))) {
        name.chop(1);
    }
    if (name.isEmpty() || name == QStringLiteral(".")) {
        return false;
    }
    if (name.startsWith(QLatin1Char('/')) || name.contains(QLatin1Char('\\'))) {
        return false;
    }
    const QStringList segments = name.split(QLatin1Char('/'));
    QStringList clean;
    for (const QString &segment : segments) {
        if (segment.isEmpty() || segment == QStringLiteral(".") || segment == QStringLiteral("..")
            || segment.contains(QChar(0))) {
            return false;
        }
        clean.append(segment);
    }
    if (clean.isEmpty()) {
        return false;
    }
    *relativePath = clean.join(QLatin1Char('/'));
    return true;
}

bool isInsideDirectory(const QString &root, const QString &path)
{
    const QString cleanRoot = QDir::cleanPath(QFileInfo(root).absoluteFilePath());
    const QString cleanTarget = QDir::cleanPath(QFileInfo(path).absoluteFilePath());
    const QString prefix = cleanRoot.endsWith(QLatin1Char('/')) ? cleanRoot : cleanRoot + QLatin1Char('/');
    return cleanTarget.size() > prefix.size() && cleanTarget.startsWith(prefix, Qt::CaseSensitive);
}

void setExtractionError(QString *errorMessage, const QString &message)
{
    if (errorMessage) {
        *errorMessage = message;
    }
}

} // namespace

bool UpdateArchive::extractTarGz(const QString &archivePath, const QString &destinationDirectory,
                                 QString *errorMessage)
{
    const QFileInfo archiveInfo(archivePath);
    if (!archiveInfo.exists() || !archiveInfo.isFile()) {
        setExtractionError(errorMessage, QStringLiteral("The update archive could not be found."));
        return false;
    }
    const QString destination = QDir::cleanPath(QFileInfo(destinationDirectory).absoluteFilePath());
    if (destination.isEmpty() || destination == QStringLiteral("/")) {
        setExtractionError(errorMessage, QStringLiteral("The update extraction folder is not valid."));
        return false;
    }
    if (!QDir().mkpath(destination)) {
        setExtractionError(errorMessage, QStringLiteral("Could not create the update extraction folder."));
        return false;
    }
    const QString root = QFileInfo(destination).absoluteFilePath();

    auto fail = [&](const QString &message) {
        setExtractionError(errorMessage, message);
        return false;
    };

    const QByteArray encodedArchive = QFile::encodeName(archivePath);
    gzFile gz = gzopen(encodedArchive.constData(), "rb");
    if (!gz) {
        return fail(QStringLiteral("Could not open the update archive."));
    }

    bool ok = true;
    QString failure;
    int entryCount = 0;
    qint64 totalWritten = 0;
    QByteArray copyBuffer(static_cast<int>(kCopyBufferSize), '\0');

    while (ok) {
        char header[kBlockSize];
        const int got = readUpTo(gz, header, kBlockSize);
        if (got < 0) {
            ok = false;
            failure = QStringLiteral("The update archive is corrupt.");
            break;
        }
        if (got == 0) {
            break;
        }
        if (got != kBlockSize) {
            ok = false;
            failure = QStringLiteral("The update archive is truncated.");
            break;
        }
        if (allZero(header, kBlockSize)) {
            break;
        }
        if (!verifyHeaderChecksum(header)) {
            ok = false;
            failure = QStringLiteral("The update archive is corrupt.");
            break;
        }
        ++entryCount;
        if (entryCount > kMaxEntries) {
            ok = false;
            failure = QStringLiteral("The update archive contains too many entries.");
            break;
        }

        const QString name = cStringField(header, 100);
        const QString prefix = cStringField(header + 345, 155);
        const QString fullName = prefix.isEmpty() ? name : (prefix + QLatin1Char('/') + name);
        const char typeFlag = header[156];
        const bool regular = typeFlag == '0' || typeFlag == '\0';
        const bool directory = typeFlag == '5';
        if (!regular && !directory) {
            ok = false;
            failure = QStringLiteral("The update archive contains an unsupported entry type.");
            break;
        }
        qint64 size = 0;
        if (!parseOctalField(header + 124, 12, &size) || size < 0) {
            ok = false;
            failure = QStringLiteral("The update archive is corrupt.");
            break;
        }
        if (directory && size != 0) {
            ok = false;
            failure = QStringLiteral("The update archive is corrupt.");
            break;
        }
        if (size > kMaxEntryBytes || totalWritten + size > kMaxTotalBytes) {
            ok = false;
            failure = QStringLiteral("The update archive is too large.");
            break;
        }
        qint64 mode = 0;
        if (!parseOctalField(header + 100, 8, &mode)) {
            ok = false;
            failure = QStringLiteral("The update archive is corrupt.");
            break;
        }

        QString relativePath;
        if (!normalizeArchivePath(fullName, directory, &relativePath)) {
            ok = false;
            failure = QStringLiteral("The update archive contains an unsafe path.");
            break;
        }
        const QString targetPath = QDir(root).filePath(relativePath);
        if (!isInsideDirectory(root, targetPath)) {
            ok = false;
            failure = QStringLiteral("The update archive contains an unsafe path.");
            break;
        }
        const QFileInfo targetInfo(targetPath);
        if (targetInfo.exists() && targetInfo.isSymLink()) {
            ok = false;
            failure = QStringLiteral("The update extraction folder contains a symbolic link.");
            break;
        }

        if (directory) {
            if (!QDir().mkpath(targetPath)) {
                ok = false;
                failure = QStringLiteral("Could not create an update folder.");
                break;
            }
            QFile::setPermissions(targetPath, permissionsFromMode(mode, true));
            continue;
        }

        const QString parentPath = QFileInfo(targetPath).absolutePath();
        if (!QDir().mkpath(parentPath)) {
            ok = false;
            failure = QStringLiteral("Could not create an update folder.");
            break;
        }
        QFile output(targetPath);
        if (!output.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            ok = false;
            failure = QStringLiteral("Could not write an update file.");
            break;
        }
        qint64 remaining = size;
        while (remaining > 0 && ok) {
            const qint64 want = qMin<qint64>(remaining, kCopyBufferSize);
            if (!readExact(gz, copyBuffer.data(), want)) {
                ok = false;
                failure = QStringLiteral("The update archive is truncated.");
                break;
            }
            if (output.write(copyBuffer.constData(), want) != want) {
                ok = false;
                failure = QStringLiteral("Could not write an update file.");
                break;
            }
            remaining -= want;
        }
        if (!ok) {
            output.close();
            break;
        }
        output.close();
        QFile::setPermissions(targetPath, permissionsFromMode(mode, false));
        totalWritten += size;

        const qint64 padding = (kBlockSize - (size % kBlockSize)) % kBlockSize;
        if (padding > 0 && !skipExact(gz, padding)) {
            ok = false;
            failure = QStringLiteral("The update archive is truncated.");
            break;
        }
    }

    if (gzclose(gz) != Z_OK && ok) {
        ok = false;
        failure = QStringLiteral("The update archive is corrupt.");
    }
    if (!ok) {
        setExtractionError(errorMessage, failure);
        QDir(root).removeRecursively();
        return false;
    }
    return true;
}

} // namespace drishti

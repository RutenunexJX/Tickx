#include "image_pair_transaction.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QTemporaryDir>
#include <QUuid>

#include <algorithm>
#include <array>
#include <filesystem>

namespace wave::detail {

QByteArray imageOwnerMark(const QByteArray& key, const QByteArray& pngHash, const QByteArray& svgBodyHash)
{
    return "<!-- Tickx SVG SHA-256 " + svgBodyHash + " -->\n<!-- Tickx image pair " + key + ' ' + pngHash + " -->";
}

namespace {

struct Digests {
    QByteArray svg, png; // An empty digest represents a file that did not exist.
    bool operator==(const Digests&) const = default;
};

struct Record {
    QString stem;
    Digests previous, next;
};

bool fail(QString& error, const QString& message)
{
    error = message;
    return false;
}

QByteArray sha256(const QByteArray& data)
{
    return QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex();
}

bool validHash(const QByteArray& hex)
{
    return hex.size() == 64 && QByteArray::fromHex(hex).toHex() == hex;
}

bool plainFilename(const QString& name)
{
    return !name.isEmpty() && name != "." && name != ".." && !name.contains(u'/')
        && !name.contains(u'\\') && !name.contains(u':');
}

bool hashContents(QFile& input, QByteArray& digest, QString& error, QIODevice* copy = nullptr, qint64 remaining = -1)
{
    QCryptographicHash hash(QCryptographicHash::Sha256);
    std::array<char, 64 * 1024> buffer;
    while (remaining != 0) {
        const qint64 size = remaining < 0 ? qint64(buffer.size()) : std::min<qint64>(remaining, buffer.size());
        const auto count = input.read(buffer.data(), size);
        if (count < 0) return fail(error, input.errorString());
        if (count == 0) {
            if (remaining > 0) return fail(error, QStringLiteral("Image was truncated: %1").arg(input.fileName()));
            break;
        }
        if (remaining > 0) remaining -= count;
        hash.addData(QByteArrayView(buffer.data(), count));
        if (copy && copy->write(buffer.data(), count) != count) return fail(error, copy->errorString());
    }
    digest = hash.result().toHex();
    return true;
}

bool readImage(const QString& path, QByteArray& digest, QString& error, QIODevice* copy = nullptr)
{
    const QFileInfo info(path);
    if (info.isSymLink() || (info.exists() && !info.isFile()))
        return fail(error, QStringLiteral("Expected a regular image file at %1").arg(path));
    digest.clear();
    if (!info.exists()) return true;
    QFile input(path);
    if (!input.open(QIODevice::ReadOnly)) return fail(error, input.errorString());
    return hashContents(input, digest, error, copy);
}

bool matches(const QString& path, const QByteArray& expected, QString& error)
{
    QByteArray actual;
    return readImage(path, actual, error)
        && (actual == expected || fail(error, QStringLiteral("Image changed outside this export: %1").arg(path)));
}

bool snapshot(const QString& path, const QString& backup, QByteArray& digest, QString& error)
{
    QFile file(backup);
    if (!file.open(QIODevice::WriteOnly | QIODevice::NewOnly)) return fail(error, file.errorString());
    if (!readImage(path, digest, error, &file)) return false;
    if (digest.isEmpty()) return file.remove() || fail(error, file.errorString());
    return file.flush() || fail(error, file.errorString());
}

bool imagePairAvailable(const QDir& output, const QString& stem, const QByteArray& key, const QByteArray* knownPng = nullptr)
{
    QFile svg(output.filePath(stem + ".svg"));
    QFile png(output.filePath(stem + ".png"));
    if (!svg.exists() && !png.exists()) return true;
    if (!svg.open(QIODevice::ReadOnly)) return false;
    const auto offset = std::max<qint64>(0, svg.size() - 320);
    if (!svg.seek(offset)) return false;
    const auto tail = svg.readAll();
    const auto prefix = "<!-- Tickx image pair " + key + ' ';
    const auto start = tail.lastIndexOf(prefix);
    if (start < 0) return false;
    const auto value = tail.mid(start + prefix.size()).trimmed();
    if (!value.endsWith(" -->")) return false;
    const auto pngHash = value.chopped(4);
    if (!validHash(pngHash)) return false;
    QString error;
    QByteArray actual;
    // Keep the last comment readable by older Tickx versions. New exports also check the SVG body.
    const QByteArray bodyPrefix = "<!-- Tickx SVG SHA-256 ";
    const auto beforeOwner = tail.left(start);
    const auto bodyStart = beforeOwner.lastIndexOf(bodyPrefix);
    if (bodyStart >= 0) {
        const auto checksum = beforeOwner.mid(bodyStart + bodyPrefix.size()).trimmed();
        if (!checksum.endsWith(" -->")) return false;
        const auto bodyHash = checksum.chopped(4);
        if (!validHash(bodyHash) || !svg.seek(0)
            || !hashContents(svg, actual, error, nullptr, offset + bodyStart) || actual != bodyHash) return false;
    }
    if (!png.exists()) return true;
    if (knownPng) return *knownPng == pngHash;
    return png.open(QIODevice::ReadOnly) && hashContents(png, actual, error) && actual == pngHash;
}

bool chooseStem(const QDir& output, QString& stem, const QByteArray& key, QString& error)
{
    if (key.isEmpty()) return true;
    if (QFileInfo(output.filePath(stem + ".svg")).isDir() || QFileInfo(output.filePath(stem + ".png")).isDir())
        return fail(error, QStringLiteral("An image output path is a directory: %1").arg(stem));
    const QString alternate = stem + "--" + QString::fromLatin1(key);
    if (!plainFilename(alternate)) return fail(error, QStringLiteral("Invalid image filename: %1").arg(alternate));
    if (QFileInfo::exists(output.filePath(alternate + ".svg")) || QFileInfo::exists(output.filePath(alternate + ".png"))
        || !imagePairAvailable(output, stem, key)) {
        if (!imagePairAvailable(output, alternate, key))
            return fail(error, QStringLiteral("Existing images have a different origin. Choose another output directory."));
        stem = alternate;
    }
    return true;
}

QJsonValue encodeDigest(const QByteArray& digest)
{
    return digest.isEmpty() ? QJsonValue(QJsonValue::Null) : QJsonValue(QString::fromLatin1(digest));
}

bool stage(const QString& path, const QByteArray& data, const QString& target, QString& error)
{
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::NewOnly) || file.write(data) != data.size() || !file.flush())
        return fail(error, QStringLiteral("Cannot stage %1: %2").arg(target, file.errorString()));
    if (QFileInfo::exists(target) && !file.setPermissions(QFile::permissions(target)))
        return fail(error, QStringLiteral("Cannot preserve the permissions of %1: %2").arg(target, file.errorString()));
    return true;
}

// All staged files are on the target filesystem. Rename replaces one directory entry without a copy fallback.
bool replaceFile(const QString& source, const QString& target, QString& error)
{
    std::error_code ec;
    std::filesystem::rename(QFileInfo(source).filesystemFilePath(), QFileInfo(target).filesystemFilePath(), ec);
    return !ec || fail(error, QString::fromLocal8Bit(ec.message().c_str()));
}

bool publishRecord(const QDir& journal, const QDir& output, Record& record, const ArtifactBundle& images, QString& error)
{
    QTemporaryDir staging(output.filePath(".tickx-images-XXXXXX"));
    if (!staging.isValid()) return fail(error, staging.errorString());
    const QString target = output.filePath(record.stem);
    if (!snapshot(target + ".svg", staging.filePath("previous.svg"), record.previous.svg, error)
        || !snapshot(target + ".png", staging.filePath("previous.png"), record.previous.png, error)) return false;
    if (!images.scenarioKey.isEmpty()
        && !imagePairAvailable(QDir(staging.path()), "previous", images.scenarioKey, &record.previous.png))
        return fail(error, QStringLiteral("Image ownership changed before export: %1").arg(target));
    if (!stage(staging.filePath("next.svg"), images.svg, target + ".svg", error)
        || !stage(staging.filePath("next.png"), images.png, target + ".png", error)
        || !matches(staging.filePath("next.svg"), record.next.svg, error)
        || !matches(staging.filePath("next.png"), record.next.png, error)) return false;
    const QJsonObject metadata{{"format", 1}, {"stem", record.stem},
        {"previousSvgSha256", encodeDigest(record.previous.svg)}, {"previousPngSha256", encodeDigest(record.previous.png)},
        {"newSvgSha256", encodeDigest(record.next.svg)}, {"newPngSha256", encodeDigest(record.next.png)}};
    const auto bytes = QJsonDocument(metadata).toJson();
    QFile manifest(staging.filePath("manifest.json"));
    if (!manifest.open(QIODevice::WriteOnly) || manifest.write(bytes) != bytes.size() || !manifest.flush())
        return fail(error, manifest.errorString());
    manifest.close();
    if (!QDir().rename(staging.path(), journal.path()))
        return fail(error, QStringLiteral("Cannot publish image recovery data at %1").arg(journal.path()));
    staging.setAutoRemove(false);
    return true;
}

bool loadRecord(const QDir& journal, const QString& baseName, Record& record, QString& error)
{
    QFile manifest(journal.filePath("manifest.json"));
    if (QFileInfo(journal.path()).isSymLink() || QFileInfo(journal.path()).isJunction()
        || QFileInfo(manifest).isSymLink() || !manifest.open(QIODevice::ReadOnly) || manifest.size() > 32768)
        return fail(error, QStringLiteral("Cannot read the image recovery manifest."));
    const auto obj = QJsonDocument::fromJson(manifest.readAll()).object();
    record.stem = obj.value("stem").toString();
    // A differently cased name may reach this very same journal on a case-insensitive volume.
    const bool sameBase = record.stem.compare(baseName, Qt::CaseInsensitive) == 0;
    const bool alternate = record.stem.startsWith(baseName + "--", Qt::CaseInsensitive)
        && record.stem.size() > baseName.size() + 2 && plainFilename(record.stem);
    const auto digest = [&](const char* field, QByteArray& value, bool allowMissing) {
        const auto json = obj.value(QLatin1String(field));
        value = json.toString().toLatin1();
        return (allowMissing && json.isNull()) || (json.isString() && validHash(value));
    };
    if (obj.value("format").toInt() != 1
        || (!sameBase && !alternate)
        || !digest("previousSvgSha256", record.previous.svg, true) || !digest("previousPngSha256", record.previous.png, true)
        || !digest("newSvgSha256", record.next.svg, false) || !digest("newPngSha256", record.next.png, false))
        return fail(error, QStringLiteral("The image recovery manifest is invalid."));
    return true;
}

bool retireRecord(const QDir& journal, QString& error)
{
    // Detach the complete journal first. An interrupted cleanup can never look like a pending export.
    const QString retired = QFileInfo(journal.path()).dir().filePath(".tickx-images-done-" + QUuid::createUuid().toString(QUuid::Id128));
    if (!QDir().rename(journal.path(), retired))
        return fail(error, QStringLiteral("Cannot close image recovery at %1").arg(journal.path()));
    const QDir finished(retired);
    for (const auto* name : {"previous.svg", "previous.png", "next.svg", "next.png", "restore.svg", "manifest.json"}) {
        const auto path = finished.filePath(QLatin1String(name));
        if (QFileInfo::exists(path) && !QFile::remove(path))
            return fail(error, QStringLiteral("The image pair is consistent. Could not remove completed recovery data at %1").arg(retired));
    }
    return QDir().rmdir(retired) || fail(error, QStringLiteral("Completed recovery data remains at %1").arg(retired));
}

bool restoreMixedPair(const QString& target, const QDir& journal, const Record& record, QString& error)
{
    const QString svg = target + ".svg";
    // PNG is committed last, so only the SVG can need undoing.
    if (!matches(journal.filePath("previous.png"), record.previous.png, error)) return false;
    QFile restore(journal.filePath("restore.svg"));
    if (!record.previous.svg.isEmpty()) {
        if (QFileInfo(restore).isSymLink() || (QFileInfo::exists(restore.fileName()) && !restore.remove()))
            return fail(error, QStringLiteral("Cannot stage the previous SVG at %1").arg(restore.fileName()));
        if (!restore.open(QIODevice::WriteOnly | QIODevice::NewOnly)) return fail(error, restore.errorString());
        QByteArray backupHash;
        if (!readImage(journal.filePath("previous.svg"), backupHash, error, &restore)) return false;
        if (!restore.flush()) return fail(error, restore.errorString());
        if (backupHash != record.previous.svg) return fail(error, QStringLiteral("The previous SVG backup is missing or changed."));
        if (!restore.setPermissions(QFile::permissions(svg))) return fail(error, restore.errorString());
        restore.close();
    }
    if (!matches(target + ".png", record.previous.png, error) || !matches(svg, record.next.svg, error)) return false;
    QFile createdSvg(svg);
    if (record.previous.svg.isEmpty()) {
        if (!createdSvg.remove()) return fail(error, QStringLiteral("Could not remove incomplete %1: %2").arg(svg, createdSvg.errorString()));
    } else if (!replaceFile(restore.fileName(), svg, error)) {
        return fail(error, QStringLiteral("Could not restore %1: %2").arg(svg, error));
    }
    return matches(svg, record.previous.svg, error) && matches(target + ".png", record.previous.png, error);
}

bool recoverPending(const QDir& output, const QString& baseName, const QDir& journal, QString& error)
{
    if (!QFileInfo::exists(journal.path()) && !QFileInfo(journal.path()).isSymLink()) return true;
    Record record;
    if (loadRecord(journal, baseName, record, error)) {
        const QString target = output.filePath(record.stem);
        Digests current;
        if (readImage(target + ".svg", current.svg, error) && readImage(target + ".png", current.png, error)) {
            if (current == record.previous || current == record.next) return retireRecord(journal, error);
            if (current.svg == record.next.svg && current.png == record.previous.png) {
                if (restoreMixedPair(target, journal, record, error)) return retireRecord(journal, error);
            } else {
                error = QStringLiteral("Image files changed outside the interrupted export. Review %1.svg and %1.png.").arg(target);
            }
        }
    }
    error += QStringLiteral("\nImage recovery data: %1\nResolve the lock or file conflict, then export again.").arg(journal.absolutePath());
    return false;
}

bool commit(const QDir& journal, const QString& extension, const QString& target, QString& error)
{
    return replaceFile(journal.filePath("next." + extension), target, error)
        || fail(error, QStringLiteral("Cannot replace %1: %2").arg(target, error));
}

} // namespace

bool writeImagePair(const ArtifactBundle& artifacts, const QString& directory, const QString& baseName,
                    QString* error, const std::function<void(CommittedImage)>& afterCommit,
                    ImageOutputPaths* written)
{
    if (written) *written = {};
    QString localMessage;
    QString& message = error ? *error : localMessage;
    message.clear();
    if (!plainFilename(baseName)) return fail(message, QStringLiteral("Invalid image filename: %1").arg(baseName));
    if (!QDir().mkpath(directory)) return fail(message, QStringLiteral("Cannot create output directory: %1").arg(directory));
    const QDir output(QDir(directory).absolutePath());
    QLockFile lock(output.filePath(QStringLiteral(".%1.images.lock").arg(baseName)));
    lock.setStaleLockTime(0); // A live writer may spend more than 30 seconds staging a large pair.
    if (!lock.tryLock()) return fail(message, QStringLiteral("Cannot lock the image output for %1").arg(baseName));
    const QDir journal(output.filePath(QStringLiteral(".%1.tickx-image-recovery").arg(baseName)));
    if (!recoverPending(output, baseName, journal, message)) return false;

    Record record{baseName, {}, {sha256(artifacts.svg), sha256(artifacts.png)}};
    if (!chooseStem(output, record.stem, artifacts.scenarioKey, message)) return false;
    const QString target = output.filePath(record.stem);
    const QString svg = target + ".svg", png = target + ".png";
    if (!publishRecord(journal, output, record, artifacts, message)) return false;
    if (matches(svg, record.previous.svg, message) && commit(journal, "svg", svg, message)) {
        if (afterCommit) afterCommit(CommittedImage::Svg);
        if (matches(svg, record.next.svg, message) && matches(png, record.previous.png, message)
            && commit(journal, "png", png, message)) {
            if (afterCommit) afterCommit(CommittedImage::Png);
            if (!retireRecord(journal, message)) return false;
            if (written) *written = {svg, png};
            return true;
        }
    }
    QString recoveryError;
    if (!recoverPending(output, baseName, journal, recoveryError)) message += '\n' + recoveryError;
    return false;
}

} // namespace wave::detail

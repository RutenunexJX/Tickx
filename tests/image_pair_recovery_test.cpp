#include "image_pair_transaction.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QGuiApplication>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QSvgRenderer>
#include <QTemporaryDir>
#include <QTest>
#include <cstdlib>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

namespace {

const QString base = QStringLiteral("Signals");
const QString recovery = QStringLiteral(".Signals.tickx-image-recovery");
using wave::detail::CommittedImage;
constexpr int interruptedExit = 73;

QByteArray bytes(const QString& path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray{};
}

bool writeBytes(const QString& path, const QByteArray& data)
{
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(data) == data.size() && file.flush();
}

QString digest(const QByteArray& data)
{
    return QString::fromLatin1(QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex());
}

void verifyPair(const QDir& dir, const QString& stem, const wave::ArtifactBundle& pair)
{
    QCOMPARE(bytes(dir.filePath(stem + ".svg")), pair.svg);
    QCOMPARE(bytes(dir.filePath(stem + ".png")), pair.png);
}

// Preserve actual files and full hashes when a local verification run requests evidence.
void capture(const QDir& output, const QString& phase, const QString& diagnostic = {})
{
    const auto root = qEnvironmentVariable("TICKX_IMAGE_RECOVERY_EVIDENCE");
    if (root.isEmpty()) return;
    const QDir destination(QDir(root).filePath(phase));
    QVERIFY(QDir().mkpath(destination.absolutePath()));
    QJsonObject hashes;
    const auto copyFiles = [&](const QDir& from, const QString& prefix) {
        const auto files = from.entryList({"*.png", "*.svg", "*.json"}, QDir::Files);
        for (const auto& name : files) {
            const auto data = bytes(from.filePath(name));
            QVERIFY(writeBytes(destination.filePath(prefix + name), data));
            hashes[prefix + name] = digest(data);
        }
    };
    copyFiles(output, {});
    copyFiles(QDir(output.filePath(recovery)), "recovery-");
    const auto entries = output.entryList(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot);
    const QJsonObject state{{"filesSha256", hashes}, {"diagnostic", diagnostic}, {"temporaryOutput", output.path()},
                            {"directoryEntries", QJsonArray::fromStringList(entries)}};
    QVERIFY(writeBytes(destination.filePath("state.json"), QJsonDocument(state).toJson()));
}

int childExport(const QString& directory, const QString& inputs, const QString& at)
{
    const QDir in(inputs);
    wave::ArtifactBundle bundle{bytes(in.filePath("incoming.svg")), bytes(in.filePath("incoming.png")),
                                bytes(in.filePath("key"))};
    if (bundle.svg.isEmpty() || bundle.png.isEmpty() || bundle.scenarioKey.isEmpty()) return 2;
    QString error;
    const auto boundary = at == "svg" ? CommittedImage::Svg : CommittedImage::Png;
    const bool ok = wave::detail::writeImagePair(bundle, directory, base, &error, [&](CommittedImage committed) {
        if (committed == boundary) std::_Exit(interruptedExit);
    });
    qWarning().noquote() << error;
    return ok ? 3 : 4;
}

void interruptExport(const QDir& out, const wave::ArtifactBundle& bundle, const QString& at = "svg")
{
    QTemporaryDir inputs;
    QVERIFY(inputs.isValid());
    QVERIFY(writeBytes(inputs.filePath("incoming.svg"), bundle.svg));
    QVERIFY(writeBytes(inputs.filePath("incoming.png"), bundle.png));
    QVERIFY(writeBytes(inputs.filePath("key"), bundle.scenarioKey));
    QProcess process;
    process.setProcessChannelMode(QProcess::MergedChannels);
    process.start(QCoreApplication::applicationFilePath(), {"--interrupt-export", out.path(), inputs.path(), at});
    QVERIFY2(process.waitForFinished(10000), qPrintable(process.errorString()));
    QCOMPARE(process.exitStatus(), QProcess::NormalExit);
    QVERIFY2(process.exitCode() == interruptedExit, process.readAll().constData());
    QVERIFY(QFileInfo::exists(out.filePath(recovery + "/manifest.json")));
}

#ifdef Q_OS_WIN
struct DenyDelete {
    HANDLE handle{INVALID_HANDLE_VALUE};
    bool open(const QString& path)
    {
        handle = CreateFileW(reinterpret_cast<LPCWSTR>(path.utf16()), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                             nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        return handle != INVALID_HANDLE_VALUE;
    }
    void close() { if (handle != INVALID_HANDLE_VALUE) { CloseHandle(handle); handle = INVALID_HANDLE_VALUE; } }
    ~DenyDelete() { close(); }
};
#endif

class ImagePairRecoveryTest final : public QObject {
    Q_OBJECT
    wave::ArtifactBundle original, replacement, other;
private slots:
    void initTestCase()
    {
        auto project = wave::makeDemonstrationProject();
        auto& scenario = project.scenarios.front();
        wave::ExportOptions options;
        options.width = 600;
        options.pngDpi = 96;
        const auto first = wave::generateArtifactBundle(project, scenario, options);
        options.width = 840;
        const auto second = wave::generateArtifactBundle(project, scenario, options);
        scenario.id += "-other";
        scenario.name = "Other";
        const auto third = wave::generateArtifactBundle(project, scenario, options);
        QVERIFY(first.ok() && second.ok() && third.ok());
        original = *first.artifacts;
        replacement = *second.artifacts;
        other = *third.artifacts;
        QCOMPARE(original.scenarioKey, replacement.scenarioKey);
        QVERIFY(other.scenarioKey != original.scenarioKey);
        QVERIFY(original.svg != replacement.svg && original.png != replacement.png);
        QVERIFY(QSvgRenderer(original.svg).isValid() && QSvgRenderer(replacement.svg).isValid());
        QCOMPARE(QImage::fromData(original.png).width(), 600);
        QCOMPARE(QImage::fromData(replacement.png).width(), 840);
    }

    void doubleFailureAndRetry()
    {
#ifdef Q_OS_WIN
        QTemporaryDir temp;
        const QDir out(temp.path());
        QString error;
        QVERIFY(wave::writeArtifactBundleAtomic(original, out.path(), base, &error));
        capture(out, "01-original");
        DenyDelete svgLock, pngLock;
        bool locked = false;
        const bool ok = wave::detail::writeImagePair(replacement, out.path(), base, &error, [&](CommittedImage image) {
            if (image == CommittedImage::Svg)
                locked = pngLock.open(out.filePath(base + ".png")) && svgLock.open(out.filePath(base + ".svg"));
        });
        QVERIFY(locked && !ok);
        QVERIFY2(error.contains("Cannot replace " + out.filePath("Signals.png")), qPrintable(error));
        QVERIFY2(error.contains("Could not restore " + out.filePath("Signals.svg")), qPrintable(error));
        QVERIFY2(error.contains(out.filePath(recovery)), qPrintable(error));
        verifyPair(out, base, {replacement.svg, original.png, {}});
        verifyPair(QDir(out.filePath(recovery)), "previous", original);
        capture(out, "02-double-failure", error);
        QVERIFY(!wave::writeArtifactBundleAtomic(other, out.path(), base, &error));
        QVERIFY2(error.contains(out.filePath(recovery)), qPrintable(error));
        verifyPair(out, base, {replacement.svg, original.png, {}});
        verifyPair(QDir(out.filePath(recovery)), "previous", original);
        QCOMPARE(out.entryList({"*.svg", "*.png"}, QDir::Files).size(), 2);
        svgLock.close();
        pngLock.close();
        // A different scenario using the same stem must recover this pair before resolving its own name.
        QVERIFY2(wave::writeArtifactBundleAtomic(other, out.path(), base, &error), qPrintable(error));
        verifyPair(out, base, original);
        verifyPair(out, base + "--" + QString::fromLatin1(other.scenarioKey), other);
        QVERIFY(!out.exists(recovery));
        capture(out, "03-unlocked-restored");
        QVERIFY2(wave::writeArtifactBundleAtomic(replacement, out.path(), base, &error), qPrintable(error));
        verifyPair(out, base, replacement);
        QVERIFY(!out.exists(recovery));
        QCOMPARE(out.entryList(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot).size(), 4);
        capture(out, "04-reexported");
#else
        QSKIP("Requires Windows delete-sharing semantics.");
#endif
    }

    void interruptedProcess_data()
    {
        QTest::addColumn<bool>("existing");
        QTest::addColumn<bool>("alternate");
        QTest::addColumn<QString>("boundary");
        QTest::newRow("between-commits") << true << false << "svg";
        QTest::newRow("both-committed") << true << false << "png";
        QTest::newRow("first-export") << false << false << "svg";
        QTest::newRow("colliding-name") << true << true << "svg";
    }
    void interruptedProcess()
    {
        QFETCH(bool, existing);
        QFETCH(bool, alternate);
        QFETCH(QString, boundary);
        QTemporaryDir temp;
        const QDir out(temp.path());
        QString error;
        const QString stem = alternate ? base + "--" + QString::fromLatin1(original.scenarioKey) : base;
        if (alternate) QVERIFY(wave::writeArtifactBundleAtomic(other, out.path(), base, &error));
        if (existing) QVERIFY(wave::writeArtifactBundleAtomic(original, out.path(), base, &error));
        interruptExport(out, replacement, boundary);
        QCOMPARE(bytes(out.filePath(stem + ".svg")), replacement.svg);
        if (boundary == "png") QCOMPARE(bytes(out.filePath(stem + ".png")), replacement.png);
        else if (existing) QCOMPARE(bytes(out.filePath(stem + ".png")), original.png);
        else QVERIFY(!out.exists(stem + ".png"));
        const auto row = QString::fromLatin1(QTest::currentDataTag());
        capture(out, "exit-" + row, QStringLiteral("Child exited at %1 commit with code %2").arg(boundary).arg(interruptedExit));
        QVERIFY2(wave::writeArtifactBundleAtomic(other, out.path(), base, &error), qPrintable(error));
        QVERIFY(!out.exists(recovery));
        if (existing) verifyPair(out, stem, boundary == "png" ? replacement : original);
        if (!existing || alternate) verifyPair(out, base, other);
        QCOMPARE(out.entryList(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot).size(), existing ? 4 : 2);
        capture(out, "recovered-" + row);
    }

    void protectExternalChanges_data()
    {
        QTest::addColumn<QString>("filename");
        QTest::addColumn<bool>("remove");
        QTest::newRow("edited-svg") << "Signals.svg" << false;
        QTest::newRow("edited-png") << "Signals.png" << false;
        QTest::newRow("deleted-svg") << "Signals.svg" << true;
        QTest::newRow("deleted-png") << "Signals.png" << true;
        QTest::newRow("damaged-svg-backup") << recovery + "/previous.svg" << false;
        QTest::newRow("damaged-png-backup") << recovery + "/previous.png" << false;
    }
    void protectExternalChanges()
    {
        QFETCH(QString, filename);
        QFETCH(bool, remove);
        QTemporaryDir temp;
        const QDir out(temp.path());
        QString error;
        QVERIFY(wave::writeArtifactBundleAtomic(original, out.path(), base, &error));
        interruptExport(out, replacement);
        const auto path = out.filePath(filename);
        const auto before = bytes(path);
        const QByteArray edit = filename.endsWith(".svg")
            ? QByteArray(before).replace("</svg>", "<!-- user edit --></svg>") : before + "user edit";
        QVERIFY(!before.isEmpty() && edit != before);
        QVERIFY(remove ? QFile::remove(path) : writeBytes(path, edit));
        const auto svg = bytes(out.filePath(base + ".svg")), png = bytes(out.filePath(base + ".png"));
        const auto oldSvg = bytes(out.filePath(recovery + "/previous.svg"));
        const auto oldPng = bytes(out.filePath(recovery + "/previous.png"));
        QVERIFY(!wave::writeArtifactBundleAtomic(other, out.path(), base, &error));
        QVERIFY2(error.contains(out.filePath(recovery)), qPrintable(error));
        QCOMPARE(QFileInfo::exists(path), !remove);
        verifyPair(out, base, {svg, png, {}});
        verifyPair(QDir(out.filePath(recovery)), "previous", {oldSvg, oldPng, {}});
        QVERIFY(out.exists(recovery + "/manifest.json"));
        QCOMPARE(out.entryList({"*.svg", "*.png"}, QDir::Files).size(), remove ? 1 : 2);
        capture(out, "protected-" + QString::fromLatin1(QTest::currentDataTag()), error);
        QVERIFY(writeBytes(path, before));
        QVERIFY2(wave::writeArtifactBundleAtomic(other, out.path(), base, &error), qPrintable(error));
        verifyPair(out, base, original);
    }

    void completedPairEdited_data()
    {
        QTest::addColumn<QString>("extension");
        QTest::newRow("svg") << ".svg";
        QTest::newRow("png") << ".png";
    }
    void completedPairEdited()
    {
        QFETCH(QString, extension);
        QTemporaryDir temp;
        const QDir out(temp.path());
        QString error;
        QVERIFY(wave::writeArtifactBundleAtomic(original, out.path(), base, &error));
        const auto edit = [&](const QString& stem) {
            const auto path = out.filePath(stem + extension);
            auto data = bytes(path);
            if (extension == ".svg") data.replace("</svg>", "<!-- manual edit --></svg>");
            else data += "user data";
            return writeBytes(path, data);
        };
        QVERIFY(edit(base));
        const wave::ArtifactBundle edited{bytes(out.filePath(base + ".svg")), bytes(out.filePath(base + ".png")), {}};
        QVERIFY2(wave::writeArtifactBundleAtomic(replacement, out.path(), base, &error), qPrintable(error));
        verifyPair(out, base, edited);
        const auto alternate = base + "--" + QString::fromLatin1(original.scenarioKey);
        verifyPair(out, alternate, replacement);
        QVERIFY(edit(alternate));
        const auto alternateEdit = bytes(out.filePath(alternate + extension));
        QVERIFY(!wave::writeArtifactBundleAtomic(original, out.path(), base, &error));
        verifyPair(out, base, edited);
        QCOMPARE(bytes(out.filePath(alternate + extension)), alternateEdit);
        capture(out, "completed-manual-" + QString::fromLatin1(QTest::currentDataTag()), error);
    }

    void previousReleaseMarker()
    {
        QTemporaryDir temp;
        const QDir out(temp.path());
        auto svg = original.svg;
        const auto marker = svg.lastIndexOf("<!-- Tickx SVG SHA-256 ");
        QVERIFY(marker >= 0);
        svg.truncate(marker);
        const auto legacy = "<!-- Tickx image pair " + original.scenarioKey + ' ' + digest(original.png).toLatin1() + " -->";
        QVERIFY(original.svg.right(180).trimmed().endsWith(legacy));
        svg += legacy + '\n';
        QVERIFY(writeBytes(out.filePath(base + ".svg"), svg));
        QVERIFY(writeBytes(out.filePath(base + ".png"), original.png));
        QString error;
        QVERIFY2(wave::writeArtifactBundleAtomic(replacement, out.path(), base, &error), qPrintable(error));
        verifyPair(out, base, replacement);
        QCOMPARE(out.entryList(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot).size(), 2);
    }

    void caseAliasOfPendingExport()
    {
        QTemporaryDir temp;
        const QDir out(temp.path());
        QString error;
        QVERIFY(wave::writeArtifactBundleAtomic(original, out.path(), base, &error));
        const auto alias = base.toUpper();
        if (!out.exists(alias + ".svg")) QSKIP("Requires a case-insensitive output directory.");
        interruptExport(out, replacement);
        QVERIFY2(wave::writeArtifactBundleAtomic(other, out.path(), alias, &error), qPrintable(error));
        verifyPair(out, base, original);
        verifyPair(out, alias + "--" + QString::fromLatin1(other.scenarioKey), other);
        QVERIFY(!out.exists(recovery));
    }
};

} // namespace

int main(int argc, char** argv)
{
    QGuiApplication app(argc, argv);
    const auto args = app.arguments();
    if (args.size() == 5 && args[1] == "--interrupt-export") return childExport(args[2], args[3], args[4]);
    ImagePairRecoveryTest test;
    return QTest::qExec(&test, argc, argv);
}

#include "image_pair_recovery_test.moc"

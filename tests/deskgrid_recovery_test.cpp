#include "main_window.h"
#include "wave/project_io.h"

#include <QApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QLineEdit>
#include <QMessageBox>
#include <QProcess>
#include <QPushButton>
#include <QSettings>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>

#include <cstdlib>
#include <memory>
#include <optional>

namespace {
const QString nodeA(64, QLatin1Char('a'));
const QString nodeB(64, QLatin1Char('b'));
constexpr int draftsWrittenExitCode = 73;

QString snapshot(const QString& path, const QString& node)
{
    if (node.isEmpty()) return path + ".autosave";
    const QFileInfo project(path);
    return project.absoluteDir().filePath(
        ".tickx-recovery/" + node + "/" + project.fileName() + ".autosave");
}

QByteArray sha256(const QString& path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return {};
    return QCryptographicHash::hash(file.readAll(), QCryptographicHash::Sha256).toHex();
}

wave::Tick savedDuration(const QString& path)
{
    const auto loaded = wave::loadProjectFile(path);
    return loaded.ok() && !loaded.project->scenarios.empty()
        ? loaded.project->scenarios.front().duration : -1;
}

std::unique_ptr<wave::MainWindow> openProject(const QString& path, const QString& node)
{
    const auto selected = wave::preferredProjectLoadPath(path, node);
    auto loaded = wave::loadProjectFile(selected);
    if (!loaded.ok() || loaded.project->scenarios.empty()) return {};
    auto window = std::make_unique<wave::MainWindow>(
        std::move(*loaded.project), selected, nullptr, std::nullopt, false, QString{}, node);
    window->show();
    return window;
}

bool editDuration(wave::MainWindow& window, wave::Tick duration)
{
    auto* field = window.findChild<QLineEdit*>("TimelineDurationEdit");
    if (!field) return false;
    field->setText(QString::number(duration) + " tick");
    field->setModified(true);
    QTest::keyClick(field, Qt::Key_Return);
    return window.project().scenarios.front().duration == duration
        && window.presentationState().value("dirty").toBool();
}

bool editAndWaitForAutosave(wave::MainWindow& window, wave::Tick duration)
{
    auto* watcher = window.findChild<QFutureWatcherBase*>("AutosaveWatcher");
    if (!watcher) return false;
    QSignalSpy finished(watcher, &QFutureWatcherBase::finished);
    return editDuration(window, duration) && (!finished.isEmpty() || finished.wait(6000));
}

QJsonObject save(wave::MainWindow& window)
{
    const auto state = window.automationSessionState();
    return window.executeSessionCommand("save", {
        {"expectedModelSha256", state.value("modelSha256")},
        {"expectedDiskSha256", state.value("diskSha256")},
    });
}

class DeskGridRecoveryTest : public QObject {
    Q_OBJECT
public:
    DeskGridRecoveryTest(const QString& path, bool writer) : path_(path), writer_(writer) {}

private slots:
    void sameProjectAcrossRestarts()
    {
        if (writer_) {
            writeDrafts();
            return;
        }

        wave::Project project;
        project.id = "shared";
        project.name = "Shared timing";
        wave::Scenario scenario;
        scenario.id = "scope";
        scenario.name = "Scope";
        scenario.duration = 100;
        project.scenarios.push_back(scenario);
        QString error;
        QVERIFY2(wave::saveProjectFileAtomic(project, path_, &error), qPrintable(error));
        const auto formalHash = sha256(path_);
        QVERIFY(!formalHash.isEmpty());

        QProcess writer;
        writer.setProcessChannelMode(QProcess::MergedChannels);
        writer.start(QCoreApplication::applicationFilePath(), {"--write-drafts", path_});
        QVERIFY2(writer.waitForStarted(), qPrintable(writer.errorString()));
        const auto writerPid = writer.processId();
        QVERIFY2(writer.waitForFinished(22000), qPrintable(writer.errorString()));
        const auto output = writer.readAll();
        QVERIFY2(writer.exitStatus() == QProcess::NormalExit
                     && writer.exitCode() == draftsWrittenExitCode, output.constData());
        QCOMPARE(sha256(path_), formalHash);

        const auto standaloneFile = snapshot(path_, {});
        const auto aFile = snapshot(path_, nodeA);
        const auto bFile = snapshot(path_, nodeB);
        const auto standaloneHash = sha256(standaloneFile);
        const auto aHash = sha256(aFile);
        const auto bHash = sha256(bFile);
        QCOMPARE(savedDuration(standaloneFile), 111);
        QCOMPARE(savedDuration(aFile), 222);
        QCOMPARE(savedDuration(bFile), 333);
        QCOMPARE(wave::preferredProjectLoadPath(standaloneFile, nodeA), aFile);
        QCOMPARE(wave::preferredProjectLoadPath(aFile, nodeB), bFile);
        QCOMPARE(wave::preferredProjectLoadPath(bFile, {}), standaloneFile);
        QCOMPARE(wave::preferredProjectLoadPath(path_, QString(64, QLatin1Char('c'))), path_);

        auto standalone = openProject(path_, {});
        auto b = openProject(path_, nodeB);
        QVERIFY(standalone && b);
        QCOMPARE(standalone->project().scenarios.front().duration, 111);
        QCOMPARE(b->project().scenarios.front().duration, 333);
        for (auto* window : {standalone.get(), b.get()}) {
            QCOMPARE(window->presentationState().value("project").toString(), path_);
            QVERIFY(window->presentationState().value("dirty").toBool());
        }
        QVERIFY(save(*b).value("ok").toBool());
        QCOMPARE(savedDuration(path_), 333);
        QVERIFY(QFileInfo(path_).lastModified() > QFileInfo(aFile).lastModified());
        QVERIFY(!QFileInfo::exists(bFile));
        QCOMPARE(sha256(standaloneFile), standaloneHash);
        QCOMPARE(sha256(aFile), aHash);

        QCOMPARE(wave::preferredProjectLoadPath(path_, nodeA), aFile);
        auto a = openProject(path_, nodeA);
        QVERIFY(a);
        QCOMPARE(a->presentationState().value("project").toString(), path_);
        QVERIFY(a->presentationState().value("dirty").toBool());
        QCOMPARE(a->project().scenarios.front().duration, 222);
        const auto refused = save(*a);
        QVERIFY(!refused.value("ok").toBool());
        QCOMPARE(refused.value("error").toObject().value("code").toString(), "disk-revision-conflict");
        QCOMPARE(savedDuration(path_), 333);
        QCOMPARE(sha256(aFile), aHash);

        QVERIFY(editDuration(*b, 444));
        QVERIFY(save(*b).value("ok").toBool());
        QCOMPARE(savedDuration(path_), 444);
        QVERIFY(editAndWaitForAutosave(*b, 555));
        QCOMPARE(savedDuration(bFile), 555);
        const auto nextBHash = sha256(bFile);
        const auto currentFormalHash = sha256(path_);
        auto* reload = a->findChild<QPushButton*>("ExternalProjectReloadButton");
        QVERIFY(reload);
        QTRY_VERIFY_WITH_TIMEOUT(reload->isVisible() && reload->isEnabled(), 5000);
        QTest::mouseClick(reload, Qt::LeftButton);
        QTRY_COMPARE(a->project().scenarios.front().duration, 444);
        QVERIFY(!a->presentationState().value("dirty").toBool());
        QCOMPARE(wave::preferredProjectLoadPath(path_, nodeA), path_);
        QVERIFY(!QFileInfo::exists(aFile));
        QCOMPARE(sha256(standaloneFile), standaloneHash);
        QCOMPARE(sha256(bFile), nextBHash);
        QCOMPARE(sha256(path_), currentFormalHash);

        bool discarded = false;
        QTimer::singleShot(0, b.get(), [&] {
            auto* dialog = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
            if (!dialog) return;
            if (auto* discard = dialog->button(QMessageBox::Discard)) {
                discarded = true;
                discard->click();
            } else {
                dialog->reject();
            }
        });
        QVERIFY(b->close());
        QVERIFY(discarded);
        QVERIFY(!QFileInfo::exists(bFile));
        QCOMPARE(sha256(standaloneFile), standaloneHash);
        QCOMPARE(sha256(path_), currentFormalHash);
        qInfo().noquote() << "Writer PID" << writerPid << "recovery PID" << QCoreApplication::applicationPid()
            << "formal project" << path_ << "draft durations 111/222/333 ticks, SHA-256"
            << standaloneHash << aHash << bHash;
        qInfo().noquote() << "B saved 333 ticks; A recovered 222 ticks from its older draft."
            << "A reloaded 444 ticks; B's remaining 555-tick draft SHA-256" << nextBHash
            << "formal SHA-256" << currentFormalHash;
    }

private:
    void writeDrafts()
    {
        auto standalone = openProject(path_, {});
        QVERIFY(standalone);
        QCOMPARE(standalone->project().scenarios.front().duration, 100);
        QVERIFY(editAndWaitForAutosave(*standalone, 111));
        QCOMPARE(savedDuration(snapshot(path_, {})), 111);
        QCOMPARE(wave::preferredProjectLoadPath(path_, nodeA), path_);
        auto a = openProject(path_, nodeA);
        QVERIFY(a);
        QCOMPARE(a->project().scenarios.front().duration, 100);
        QVERIFY(editAndWaitForAutosave(*a, 222));
        QCOMPARE(savedDuration(snapshot(path_, nodeA)), 222);
        QCOMPARE(wave::preferredProjectLoadPath(path_, nodeB), path_);
        auto b = openProject(path_, nodeB);
        QVERIFY(b);
        QCOMPARE(b->project().scenarios.front().duration, 100);
        QVERIFY(editAndWaitForAutosave(*b, 333));
        QCOMPARE(savedDuration(snapshot(path_, nodeB)), 333);
        // End just this fixture process with three dirty windows, bypassing normal Save/Discard.
        std::_Exit(draftsWrittenExitCode);
    }

    QString path_;
    bool writer_;
};
}

int main(int argc, char** argv)
{
    QApplication app(argc, argv);
    QApplication::setQuitOnLastWindowClosed(false);
    const auto args = app.arguments();
    const bool writer = args.value(1) == "--write-drafts";
    std::optional<QTemporaryDir> directory;
    QString path;
    if (writer) {
        if (args.size() != 3) return 2;
        path = args.at(2);
    } else {
        directory.emplace();
        if (!directory->isValid()) return 2;
        path = QDir(QFileInfo(directory->path()).canonicalFilePath()).filePath("shared.wave.json");
    }
    const auto root = QFileInfo(path).absoluteDir();
    const auto settings = root.filePath("settings");
    qputenv("WAVEWORKBENCH_SETTINGS_DIR", settings.toUtf8());
    qputenv("WAVEWORKBENCH_RECOVERY_DIR", root.filePath("recovery").toUtf8());
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings);
    DeskGridRecoveryTest test(path, writer);
    return writer ? QTest::qExec(&test, QStringList{args.front()}) : QTest::qExec(&test, argc, argv);
}

#include "deskgrid_recovery_test.moc"

#include "main_window.h"
#include "wave_canvas.h"
#include "wave/project_io.h"

#include <QAction>
#include <QApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFile>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QLineEdit>
#include <QLockFile>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QProcess>
#include <QPushButton>
#include <QSettings>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <QUrl>

#include <cstdlib>
#include <filesystem>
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
        std::move(*loaded.project), selected, nullptr, std::nullopt, node);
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
    void residentNodeViews()
    {
        if (writer_) return;
        const auto project = wave::makeDemonstrationProject();
        wave::MainWindow a(project, path_, nullptr, std::nullopt, nodeA);
        wave::MainWindow b(project, path_, nullptr, std::nullopt, nodeB);
        auto* first = a.findChild<wave::WaveCanvas*>("WaveCanvas");
        auto* second = b.findChild<wave::WaveCanvas*>("WaveCanvas");
        QVERIFY(first && second);
        for (auto* window : {&a, &b}) {
            window->resize(1200, 700);
            window->show();
        }
        QCoreApplication::processEvents();
        first->goToTick(25'000);
        second->goToTick(105'000);
        QVERIFY(first->setVisibleTimeRange(10'000, 40'000));
        QVERIFY(second->setVisibleTimeRange(90'000, 125'000));
        const auto viewA = a.presentationState();
        const auto viewB = b.presentationState();
        QCOMPARE(viewA.value("cursor").toString(), QStringLiteral("25000"));
        QCOMPARE(viewB.value("cursor").toString(), QStringLiteral("105000"));
        QVERIFY(viewA.value("start") != viewB.value("start"));
        for (int cycle = 0; cycle < 3; ++cycle) {
            a.hide(); b.show();
            QCoreApplication::processEvents();
            QCOMPARE(b.presentationState(), viewB);
            b.hide(); a.show();
            QCoreApplication::processEvents();
            QCOMPARE(a.presentationState(), viewA);
        }
        qInfo() << "Resident drawing views" << viewA << viewB;
    }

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

    void concurrentStandaloneDrafts()
    {
        if (writer_) return;
        for (bool untitled : {false, true}) {
            QTemporaryDir dir;
            QVERIFY(dir.isValid());
            const auto path = untitled ? QString{} : dir.filePath("shared.wave.json");
            const auto primary = untitled ? wave::untitledRecoveryPath() : path + ".autosave";
            auto project = wave::makeDemonstrationProject();
            if (!untitled) QVERIFY(wave::saveProjectFileAtomic(project, path));
            auto a = std::make_unique<wave::MainWindow>(project, path);
            auto b = std::make_unique<wave::MainWindow>(project, path);
            a->show();
            b->show();
            QVERIFY(editAndWaitForAutosave(*a, 310'000));
            QCOMPARE(wave::preferredProjectLoadPath(path), path);
            QVERIFY(editAndWaitForAutosave(*b, 420'000));
            QCOMPARE(savedDuration(primary), 310'000);
            QCOMPARE(wave::preferredProjectLoadPath(path), path);

            // Save the owner of the original path first to exercise sibling discovery.
            const auto state = a->automationSessionState();
            const auto reply = a->executeSessionCommand("save", {
                {"projectPath", untitled ? dir.filePath("named.wave.json") : path},
                {"expectedModelSha256", state.value("modelSha256")},
                {"expectedDiskSha256", untitled ? QJsonValue("missing") : state.value("diskSha256")},
            });
            QVERIFY(reply.value("ok").toBool());
            QVERIFY(!QFileInfo::exists(primary));
            QCOMPARE(wave::preferredProjectLoadPath(path), path);
            b.reset();
            const auto sibling = wave::preferredProjectLoadPath(path);
            QVERIFY(sibling != primary && sibling != path);
            QCOMPARE(savedDuration(sibling), 420'000);
            auto restored = openProject(path, {});
            QVERIFY(restored && restored->presentationState().value("dirty").toBool());
            QCOMPARE(restored->project().scenarios.front().duration, 420'000);
            QCOMPARE(restored->automationSessionState().value("projectPath").toString(), path);
            if (!untitled) {
                QVERIFY(!save(*restored).value("ok").toBool());
                QCOMPARE(savedDuration(path), 310'000);
            }
            restored.reset();
            QVERIFY(QFile::remove(sibling));
        }
    }

    void distinctProjectPaths_data()
    {
        QTest::addColumn<QString>("first");
        QTest::addColumn<QString>("second");
        QTest::newRow("micro-mu") << QStringLiteral("\u00b5s") << QStringLiteral("\u03bcs");
        QTest::newRow("K-kelvin") << QStringLiteral("K") << QStringLiteral("\u212a");
        QTest::newRow("sigma-final") << QStringLiteral("\u03c3") << QStringLiteral("\u03c2");
        QTest::newRow("control") << QStringLiteral("A") << QStringLiteral("B");
    }

    void distinctProjectPaths()
    {
        if (writer_) return;
        QFETCH(QString, first);
        QFETCH(QString, second);
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QDir root(QFileInfo(dir.path()).canonicalFilePath());
        const auto a = root.filePath(first + ".wave.json");
        const auto b = root.filePath(second + ".wave.json");
        auto project = wave::makeDemonstrationProject();
        project.scenarios.front().duration = 290'000;
        QVERIFY(wave::saveProjectFileAtomic(project, a));
        if (QFileInfo::exists(b)) QSKIP("The volume resolves these spellings to the same file");
        const auto originalA = sha256(a);
        project.scenarios.front().duration = 330'000;
        QVERIFY(wave::saveProjectFileAtomic(project, b));
        QSettings{}.remove("files/recentProjects");
        auto window = openProject(a, {});
        QVERIFY(window);
        auto* canvas = window->findChild<wave::WaveCanvas*>("WaveCanvas");
        QVERIFY(canvas);
        const auto current = [&] { return window->automationSessionState().value("projectPath").toString(); };
        for (const auto& target : {b, a}) {
            canvas->goToTick(target == b ? 25'000 : 105'000);
            QMimeData mime;
            mime.setUrls({QUrl::fromLocalFile(target)});
            QDragEnterEvent enter({3, 4}, Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
            QApplication::sendEvent(canvas->viewport(), &enter);
            QVERIFY(enter.isAccepted());
            QDropEvent drop({3, 4}, Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
            QApplication::sendEvent(canvas->viewport(), &drop);
            QVERIFY(drop.isAccepted());
            QCoreApplication::processEvents();
            QCOMPARE(current(), target);
        }
        QCOMPARE(canvas->cursorTick(), 25'000);
        auto* recent = window->findChild<QMenu*>("RecentProjectsMenu");
        QVERIFY(recent);
        QCoreApplication::processEvents();
        QCOMPARE(recent->actions().size(), 2);
        QCOMPARE(recent->actions().at(0)->data().toString(), a);
        QCOMPARE(recent->actions().at(1)->data().toString(), b);
        recent->actions().at(1)->trigger();
        QCOMPARE(current(), b);
        QCOMPARE(canvas->cursorTick(), 105'000);
        QVERIFY(window->openSuiteProject(a));
        QCOMPARE(current(), a);
        QVERIFY(window->executeSessionCommand("open", {{"projectPath", b}}).value("ok").toBool());
        QCOMPARE(current(), b);
        QCOMPARE(window->project().scenarios.front().duration, 330'000);
        QVERIFY(editDuration(*window, 540'000));
        QVERIFY(save(*window).value("ok").toBool());
        QCOMPARE(savedDuration(b), 540'000);
        QCOMPARE(sha256(a), originalA);
    }

    void siblingDraftOwner_data() { distinctProjectPaths_data(); }

    void siblingDraftOwner()
    {
        if (writer_) return;
        QFETCH(QString, first);
        QFETCH(QString, second);
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto a = dir.filePath(first + ".wave.json");
        const auto b = dir.filePath(second + ".wave.json");
        auto project = wave::makeDemonstrationProject();
        QVERIFY(wave::saveProjectFileAtomic(project, a));
        if (QFileInfo::exists(b)) QSKIP("The volume resolves these spellings to the same file");
        QVERIFY(wave::saveProjectFileAtomic(project, b));
        const auto primary = snapshot(b, {});
        const auto sibling = primary + ".0123456789abcdef0123456789abcdef.autosave";
        project.scenarios.front().duration = 490'000;
        QVERIFY(wave::saveProjectFileAtomic(project, sibling));
        QFile draft(sibling);
        QVERIFY(draft.open(QIODevice::ReadWrite));
        QVERIFY(draft.setFileTime(QDateTime::currentDateTimeUtc().addSecs(10),
                                  QFileDevice::FileModificationTime));
        draft.close();
        const auto originalDraft = sha256(sibling);
        std::unique_ptr<QLockFile> reservation;
        QCOMPARE(wave::preferredProjectLoadPath(a, {}, &reservation), a);
        QVERIFY(!reservation);
        QCOMPARE(wave::preferredProjectLoadPath(b), sibling);
        const auto alias = dir.filePath(second + ".WAVE.JSON");
        if (QFileInfo::exists(alias)) {
            QVERIFY(wave::sameFilePath(alias, b));
            QCOMPARE(savedDuration(wave::preferredProjectLoadPath(alias)), 490'000);
        }
        QVERIFY(wave::saveProjectFileAtomic(project, primary));
        QCOMPARE(wave::preferredProjectLoadPath(a, {}, &reservation), a);
        QVERIFY(!reservation);
        QCOMPARE(wave::preferredProjectLoadPath(b, {}, &reservation), sibling);
        QVERIFY(reservation);
        QCOMPARE(sha256(sibling), originalDraft);
    }

    void saveCannotReplaceOwnSnapshot()
    {
        if (writer_) return;
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto path = dir.filePath("ledger.wave.json");
        const auto draft = snapshot(path, {});
        auto project = wave::makeDemonstrationProject();
        project.scenarios.front().duration = 370'000;
        QVERIFY(wave::saveProjectFileAtomic(project, path));
        auto window = openProject(path, {});
        QVERIFY(window);
        QVERIFY(editAndWaitForAutosave(*window, 480'000));
        const auto originalDraft = sha256(draft);
        QCOMPARE(savedDuration(draft), 480'000);
        QStringList targets{draft, dir.filePath("./ledger.wave.json.autosave")};
        if (QFileInfo::exists(draft.toUpper())) targets << draft.toUpper();
        const auto alias = dir.filePath("other-name.wave.json");
        std::error_code ec;
        std::filesystem::create_hard_link(QFileInfo(draft).filesystemAbsoluteFilePath(),
                                          QFileInfo(alias).filesystemAbsoluteFilePath(), ec);
        if (!ec) targets << alias;
        QVERIFY(editDuration(*window, 590'000));
        const auto state = window->automationSessionState();
        for (const auto& target : targets) {
            for (const bool dryRun : {false, true}) {
                const auto reply = window->executeSessionCommand("save", {
                    {"projectPath", target}, {"dryRun", dryRun},
                    {"expectedDiskSha256", QString::fromLatin1(originalDraft)},
                    {"expectedModelSha256", state.value("modelSha256")},
                });
                QVERIFY(!reply.value("ok").toBool());
                QCOMPARE(reply.value("error").toObject().value("code").toString(), "write-failed");
                QVERIFY(!reply.value("written").toBool());
                const auto after = window->automationSessionState();
                QCOMPARE(after.value("projectPath"), state.value("projectPath"));
                QCOMPARE(after.value("modelSha256"), state.value("modelSha256"));
                QVERIFY(after.value("dirty").toBool());
                QCOMPARE(sha256(draft), originalDraft);
                QCOMPARE(savedDuration(path), 370'000);
            }
        }
        QVERIFY(save(*window).value("ok").toBool());
        QCOMPARE(savedDuration(path), 590'000);
        QVERIFY(!QFileInfo::exists(draft));
    }

    void explicitSnapshotOpen_data()
    {
        QTest::addColumn<QString>("mode");
        for (const auto* mode : {"missing", "invalid", "locked", "valid"})
            QTest::newRow(mode) << QString::fromLatin1(mode);
    }

    void explicitSnapshotOpen()
    {
        if (writer_) return;
        QFETCH(QString, mode);
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto path = dir.filePath("ledger.wave.json");
        const auto draft = snapshot(path, {});
        auto project = wave::makeDemonstrationProject();
        project.scenarios.front().duration = 370'000;
        QVERIFY(wave::saveProjectFileAtomic(project, path));
        project.scenarios.front().duration = 480'000;
        if (mode == "invalid") {
            QFile broken(draft);
            QVERIFY(broken.open(QIODevice::NewOnly | QIODevice::WriteOnly));
            QCOMPARE(broken.write("{"), 1);
        } else if (mode != "missing") {
            QVERIFY(wave::saveProjectFileAtomic(project, draft));
        }
        QLockFile lock(draft + ".lock");
        if (mode == "locked") QVERIFY(lock.tryLock());
        const auto digest = sha256(draft);
        if (mode != "valid") {
            QVERIFY(wave::preferredProjectLoadPath(draft).isEmpty());
            QCOMPARE(wave::preferredProjectLoadPath(path), path);
        }
        project.scenarios.front().duration = 220'000;
        wave::MainWindow window(project, {});
        const auto before = window.automationSessionState();
        const auto reply = window.executeSessionCommand("open", {{"projectPath", draft}});
        const auto after = window.automationSessionState();
        QCOMPARE(reply.value("ok").toBool(), mode == "valid");
        QCOMPARE(after.value("dirty").toBool(), mode == "valid");
        if (mode == "valid") {
            QCOMPARE(window.project().scenarios.front().duration, 480'000);
            QCOMPARE(after.value("projectPath").toString(), path);
        } else {
            QCOMPARE(reply.value("error").toObject().value("code").toString(), "project-open-failed");
            QCOMPARE(after.value("projectPath"), before.value("projectPath"));
            QCOMPARE(after.value("modelSha256"), before.value("modelSha256"));
            QCOMPARE(window.project().scenarios.front().duration, 220'000);
        }
        QCOMPARE(sha256(draft), digest);
        QCOMPARE(savedDuration(path), 370'000);
    }

    void standaloneRecovery_data()
    {
        QTest::addColumn<bool>("external");
        QTest::addColumn<bool>("legacy");
        QTest::newRow("unchanged-base") << false << false;
        QTest::newRow("changed-after-draft") << true << false;
        QTest::newRow("legacy-without-baseline") << true << true;
    }

    void standaloneRecovery()
    {
        QFETCH(bool, external);
        QFETCH(bool, legacy);
        QTemporaryDir dir;
        const auto path = dir.filePath("standalone.wave.json");
        wave::Project project;
        project.id = "standalone";
        project.name = "Standalone";
        wave::Scenario scenario;
        scenario.id = "scope";
        scenario.name = "Scope";
        scenario.duration = 100;
        project.scenarios.push_back(scenario);
        project.extensions["_tickxDeskGridRecoveryV2"] = R"("user extension")";
        QString error;
        QVERIFY(wave::saveProjectFileAtomic(project, path, &error));
        auto writer = openProject(path, {});
        QVERIFY(writer);
        QVERIFY(editAndWaitForAutosave(*writer, 111));
        writer.reset();
        const auto draft = snapshot(path, {});
        QCOMPARE(savedDuration(draft), 111);
        if (legacy) {
            auto old = wave::loadProjectFile(draft);
            QVERIFY(old.ok());
            old.project->extensions.erase("_tickxDeskGridRecoveryV2");
            QVERIFY(wave::saveProjectFileAtomic(*old.project, draft, &error));
        }
        if (external) {
            project.scenarios.front().duration = 444;
            QVERIFY(wave::saveProjectFileAtomic(project, path, &error));
            QFile changed(path);
            QVERIFY(changed.open(QIODevice::ReadWrite));
            QVERIFY(changed.setFileTime(QFileInfo(draft).lastModified().addSecs(2), QFileDevice::FileModificationTime));
        }
        const auto before = sha256(path);
        const auto selected = wave::preferredProjectLoadPath(legacy ? draft : path);
        QCOMPARE(selected, draft);
        auto recovered = openProject(selected, {});
        QVERIFY(recovered);
        QCOMPARE(recovered->project().scenarios.front().duration, 111);
        if (!legacy) QCOMPARE(recovered->project().extensions, project.extensions);
        const auto native = QApplication::platformName() == "windows";
        if (native) {
            recovered->activateWindow();
            QVERIFY(QTest::qWaitForWindowActive(recovered.get()));
        }
        bool conflict = false;
        QTimer monitor;
        connect(&monitor, &QTimer::timeout, recovered.get(), [&] {
            if (auto* dialog = qobject_cast<QMessageBox*>(QApplication::activeModalWidget())) {
                conflict = dialog->windowTitle().contains("changed on disk", Qt::CaseInsensitive);
                dialog->reject();
            }
        });
        monitor.start(15);
        if (native) QTest::keyClick(recovered->windowHandle(), Qt::Key_S, Qt::ControlModifier);
        else QVERIFY(QMetaObject::invokeMethod(recovered.get(), "saveProject", Qt::DirectConnection));
        monitor.stop();
        QCOMPARE(conflict, external);
        QCOMPARE(savedDuration(path), external ? 444 : 111);
        if (external) {
            QCOMPARE(sha256(path), before);
            QVERIFY(QFileInfo::exists(draft));
            QVERIFY(!save(*recovered).value("ok").toBool());
        } else {
            QVERIFY(!QFileInfo::exists(draft));
            const auto saved = wave::loadProjectFile(path);
            QVERIFY(saved.ok());
            QCOMPARE(saved.project->extensions, project.extensions);
        }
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

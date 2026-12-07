#include "wave/simulation_runner.h"

#include <QCoreApplication>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QProcess>
#include <QSaveFile>
#include <QTemporaryDir>
#include <QTimer>
#include <qt_windows.h>

#include <array>
#include <iostream>

namespace {

QString pidFile(const QDir& directory, int depth)
{
    return directory.filePath(QString::number(depth) + ".pid");
}

int fixture(const QDir& directory, int depth)
{
    QProcess child;
    if (depth < 2) {
        child.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments* args) {
            args->flags |= CREATE_NO_WINDOW;
        });
        child.start(QCoreApplication::applicationFilePath(),
            {"--compiler-child", directory.absolutePath(), QString::number(depth + 1)});
        if (!child.waitForStarted(2000)) return 2;
    }
    QSaveFile pid(pidFile(directory, depth));
    if (!pid.open(QIODevice::WriteOnly) || pid.write(QByteArray::number(GetCurrentProcessId())) < 0
        || !pid.commit()) return 3;
    QTimer::singleShot(10'000, QCoreApplication::instance(), &QCoreApplication::quit);
    return QCoreApplication::exec();
}

bool verifyTree(bool cancel)
{
    QTemporaryDir directory;
    if (!directory.isValid()) return false;
    std::array<HANDLE, 3> handles{};
    wave::ProcessRunner runner;
    wave::ProcessRunRequest request;
    request.program = QCoreApplication::applicationFilePath();
    request.arguments = {"--compiler-child", directory.path(), "0"};
    request.timeoutMs = cancel ? 6'000 : 2'000;
    QEventLoop loop;
    QTimer poll;
    bool observedAlive = false;
    bool stopRequested = false;
    bool stoppedAtCompletion = false;
    auto state = wave::ProcessRunState::StartFailed;
    QString diagnostic;
    if (!runner.start(request, [&](wave::ProcessRunResult result) {
            state = result.state;
            diagnostic = result.errorMessage;
            stoppedAtCompletion = observedAlive;
            for (const auto handle : handles)
                stoppedAtCompletion &= handle && WaitForSingleObject(handle, 0) == WAIT_OBJECT_0;
            loop.quit();
        })) return false;
    QObject::connect(&poll, &QTimer::timeout, [&] {
        for (std::size_t i = 0; i < handles.size(); ++i) {
            if (handles[i]) continue;
            QFile file(pidFile(QDir(directory.path()), static_cast<int>(i)));
            if (!file.open(QIODevice::ReadOnly)) return;
            handles[i] = OpenProcess(SYNCHRONIZE | PROCESS_TERMINATE, FALSE, file.readAll().toUInt());
            if (!handles[i]) return;
        }
        poll.stop();
        observedAlive = true;
        for (const auto handle : handles)
            observedAlive &= WaitForSingleObject(handle, 0) == WAIT_TIMEOUT;
        if (cancel) stopRequested = runner.cancel();
    });
    poll.start(10);
    QTimer::singleShot(8'000, &loop, &QEventLoop::quit);
    loop.exec();
    for (const auto handle : handles) {
        if (!handle) continue;
        if (WaitForSingleObject(handle, 0) == WAIT_TIMEOUT) TerminateProcess(handle, 1);
        CloseHandle(handle);
    }
    const bool expected = state == (cancel ? wave::ProcessRunState::Cancelled : wave::ProcessRunState::TimedOut);
    std::cout << std::boolalpha << (cancel ? "cancel" : "timeout") << ": three living processes=" << observedAlive
        << ", all exited at completion=" << stoppedAtCompletion << ", expected status=" << expected
        << ", diagnostic=" << diagnostic.toStdString() << '\n';
    return observedAlive && stoppedAtCompletion && expected && (!cancel || stopRequested);
}

} // namespace

int main(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
    const auto args = app.arguments();
    if (args.size() == 4 && args[1] == "--compiler-child")
        return fixture(QDir(args[2]), args[3].toInt());
    const bool cancelled = verifyTree(true);
    const bool timedOut = verifyTree(false);
    return cancelled && timedOut ? 0 : 1;
}

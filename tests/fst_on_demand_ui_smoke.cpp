#include "main_window.h"
#include "trace_canvas.h"
#include "trace_signal_browser.h"

#include "wave/model.h"
#include "wave/stimulus_scenario.h"

#include <QApplication>
#include <QAction>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFileDialog>
#include <QFileInfo>
#include <QLabel>
#include <QPixmap>
#include <QPersistentModelIndex>
#include <QProgressBar>
#include <QScrollBar>
#include <QStatusBar>
#include <QTemporaryDir>
#include <QThread>
#include <QTimer>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <algorithm>
#include <functional>

namespace {
bool waitFor(const std::function<bool()>& condition)
{
    QElapsedTimer timeout;
    timeout.start();
    while (!condition() && timeout.elapsed() < 8000) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 30);
        QThread::msleep(5);
    }
    return condition();
}
}

int main(int argc, char* argv[])
{
    QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    QApplication application(argc, argv);
    const auto args = application.arguments();
    if (args.size() < 2 || args.size() > 3) return 2;
    const auto operation = args.value(2, "load");
    QTemporaryDir files;
    const auto source = qEnvironmentVariable("WAVE_FST_TEST_FIXTURE",
        QDir(QStringLiteral(WAVE_SOURCE_DIR)).filePath("tests/fixtures/traces/wellen-counter.fst"));
    const auto path = files.filePath("counter.fst");
    if (!files.isValid() || !QFile::copy(source, path)) return 2;

    const QDir contracts(qEnvironmentVariable("WAVE_FST_TEST_CONTRACTS",
        QDir(QStringLiteral(WAVE_SOURCE_DIR)).filePath("tests/fixtures/simulation/fixed-counter")));
    const auto contract = [&](const QString& name) {
        QFile file(contracts.filePath(name));
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray{};
    };
    const auto manifest = wave::parseZeroSlackModuleManifest(contract("manifest.json"));
    auto stimulus = wave::parseZeroSlackStimulusScenario(contract("stimulus.json"));
    if (!manifest.ok() || !stimulus.ok()) { qCritical() << manifest.error << stimulus.error; return 3; }
    const auto port = std::find_if(stimulus.scenario->ports.begin(), stimulus.scenario->ports.end(),
        [](const auto& p) { return p.binding.name == "count_o"; });
    if (port == stimulus.scenario->ports.end()) { qCritical() << "Missing count_o port"; return 3; }
    stimulus.scenario->schemaVersion = wave::ZeroSlackStimulusScenario::CurrentSchemaVersion;
    port->expectedSegments = {{0, stimulus.scenario->duration, "0x0"}};
    const auto expected = wave::parseZeroSlackStimulusScenario(
        wave::serializeZeroSlackStimulusScenario(*stimulus.scenario));
    if (!expected.ok()) { qCritical() << expected.error; return 3; }
    auto restored = wave::restoreZeroSlackStimulusScenario(*manifest.manifest, *expected.scenario);
    if (!restored.ok()) { qCritical() << restored.error; return 3; }
    auto project = std::move(*restored.project);
    project.name = "FST on-demand trace";
    project.timeBase = {1'000'000'000'000};
    project.importedTraces.clear();
    if (project.scenarios.empty() || project.scenarios.front().lanes.empty()) return 3;
    auto& scenario = project.scenarios.front();
    const auto lane = std::find_if(scenario.lanes.begin(), scenario.lanes.end(),
        [](const auto& item) { return item.name == "count_o"; });
    if (lane == scenario.lanes.end()) { qCritical() << "Missing count_o lane"; return 3; }
    lane->extensions["waveSimulation.traceName"] = R"("counter")";
    wave::SimulationCheckDefinition valueCheck;
    valueCheck.id = "counter-at-zero";
    valueCheck.name = "Counter at zero";
    valueCheck.kind = wave::SimulationCheckKind::ValueAtTick;
    valueCheck.laneId = lane->id;
    valueCheck.expectedValue = "0x0";
    QString checkError;
    if (!wave::storeSimulationChecks(scenario, {valueCheck}, &checkError)) { qCritical() << checkError; return 3; }

    wave::ImportedTrace trace;
    trace.id = "fst-on-demand";
    trace.path = path.toStdString();
    trace.format = "fst";
    trace.signalMapping[lane->id] = "tb.dut.counter";
    project.importedTraces.push_back(std::move(trace));

    wave::MainWindow window(
        std::move(project),
        {},
        nullptr,
        std::nullopt,
        true,
        qEnvironmentVariable("WAVE_FST_TEST_READER", QStringLiteral(WAVE_WELLEN_READER)));
    window.resize(1'420, 900);
    window.show();

    QElapsedTimer elapsed;
    elapsed.start();
    QEventLoop loop;
    QTimer poll;
    poll.setInterval(25);
    QObject::connect(&poll, &QTimer::timeout, &loop, [&] {
        if (window.property("wavewidgets.fstRequiredSignalsLoaded").toBool()
            || elapsed.elapsed() > 8'000) {
            loop.quit();
        }
    });
    poll.start();
    loop.exec();

    if (!window.property("wavewidgets.fstRequiredSignalsLoaded").toBool()
        || window.property("wavewidgets.fstSignalCount").toULongLong() != 8
        || window.property("wavewidgets.fstLoadedSignalCount").toULongLong() != 1) {
        return 4;
    }
    auto* browser = window.findChild<wave::TraceSignalBrowser*>(
        QStringLiteral("TraceSignalBrowser"));
    auto* tree = window.findChild<QTreeWidget*>(
        QStringLiteral("TraceHierarchyTree"));
    auto* summary = window.findChild<QLabel*>(
        QStringLiteral("TraceHierarchySummary"));
    if (!browser) return 50;
    if (!tree) return 51;
    if (tree->topLevelItemCount() == 0) return 52;
    if (!summary) return 53;
    if (!summary->text().contains(QStringLiteral("1 loaded"))) return 54;

    QTreeWidgetItem* secondSignal = nullptr;
    for (QTreeWidgetItemIterator iterator(tree); *iterator; ++iterator) {
        if ((*iterator)->data(0, Qt::UserRole + 1).toString()
            == QStringLiteral("tb.dut.overflow")) {
            secondSignal = *iterator;
            break;
        }
    }
    if (!secondSignal) return 55;
    auto* canvas = window.findChild<wave::TraceCanvas*>("ActualTraceCanvas");
    if (!canvas) return 57;
    const QPersistentModelIndex scopeIndex(tree->model()->index(0, 0));
    for (int i = 0; i < 8; ++i) canvas->zoomIn();
    canvas->horizontalScrollBar()->setValue(canvas->horizontalScrollBar()->maximum() / 2);
    const int scrollPosition = canvas->horizontalScrollBar()->value();
    if (!scopeIndex.isValid() || scrollPosition <= 0) return 58;
    secondSignal->setCheckState(0, Qt::Checked);
    elapsed.restart();
    QEventLoop secondLoad;
    QObject::disconnect(&poll, nullptr, &loop, nullptr);
    QObject::connect(&poll, &QTimer::timeout, &secondLoad, [&] {
        if ((window.property("wavewidgets.fstLoadedSignalCount").toULongLong() == 2
             && !window.statusBar()->currentMessage().startsWith(
                 QStringLiteral("Loading")))
            || elapsed.elapsed() > 8'000) {
            secondLoad.quit();
        }
    });
    secondLoad.exec();
    if (window.property("wavewidgets.fstLoadedSignalCount").toULongLong() != 2
        || !summary->text().contains(QStringLiteral("2 loaded"))) {
        return 56;
    }
    if (!scopeIndex.isValid() || canvas->horizontalScrollBar()->value() != scrollPosition) return 59;

    const auto screenshot = QFileInfo(application.arguments().at(1)).absoluteFilePath();
    QDir().mkpath(QFileInfo(screenshot).absolutePath());
    if (!window.grab().save(screenshot)) return 6;
    QTreeWidgetItem* next = nullptr;
    for (QTreeWidgetItemIterator it(tree); *it; ++it) {
        if (!(*it)->data(0, Qt::UserRole + 1).toString().isEmpty()
            && (*it)->checkState(0) == Qt::Unchecked && (*it)->childCount() == 0) {
            next = *it;
            break;
        }
    }
    if (!next) return 60;
    QFile changed(path);
    if (!changed.open(QIODevice::ReadWrite)
        || !changed.setFileTime(QFileInfo(path).lastModified().addSecs(5), QFileDevice::FileModificationTime)) return 61;
    changed.close();
    next->setCheckState(0, Qt::Checked);
    auto* checkSummary = window.findChild<QLabel*>("SimulationCheckSummary");
    if (operation == "compare") {
        if (!QMetaObject::invokeMethod(&window, "runCompare")
            || !window.statusBar()->currentMessage().contains("after the required FST")) return 62;
    } else if (operation == "checks") {
        if (!QMetaObject::invokeMethod(&window, "runSimulationChecks") || !checkSummary
            || !checkSummary->text().contains("after the required FST")) return 63;
    }
    if (!waitFor([&] { return window.statusBar()->currentMessage().contains("Re-import the trace"); })) return 64;
    if (!window.statusBar()->currentMessage().contains("rejected")
        || window.property("wavewidgets.fstLoadedSignalCount").toInt() != 2) return 65;
    if (operation == "checks" && !checkSummary->text().contains("Re-import")) return 66;
    if (auto* progress = window.findChild<QProgressBar*>("TraceProgress"); progress && !progress->isHidden()) return 67;
    for (auto* action : window.findChildren<QAction*>()) {
        if (action->text() == "Cancel import" && action->isEnabled()) return 68;
    }
    bool selected = false;
    QTimer::singleShot(0, &window, [&] {
        auto* dialog = qobject_cast<QFileDialog*>(QApplication::activeModalWidget());
        if (!dialog) return;
        dialog->selectFile(path);
        selected = QMetaObject::invokeMethod(dialog, "accept");
    });
    if (!QMetaObject::invokeMethod(&window, "importTrace") || !selected) return 69;
    if (!waitFor([&] {
        return window.property("wavewidgets.fstRequiredSignalsLoaded").toBool()
            && window.property("wavewidgets.fstLoadedSignalCount").toInt() >= 3;
    })) return 70;
    if (!QMetaObject::invokeMethod(&window, "runCompare")) return 71;
    const auto compare = window.property("wavewidgets.comparisonStatus").toString();
    if (compare != "match" && compare != "mismatch") {
        const auto* summaryLabel = window.findChild<QLabel*>("CompareSummary");
        qCritical() << "Comparison after re-import:" << compare
                    << (summaryLabel ? summaryLabel->text() : window.statusBar()->currentMessage());
        return 72;
    }
    if (operation == "checks") {
        if (!QMetaObject::invokeMethod(&window, "runSimulationChecks")) return 73;
        const auto status = window.property("wavewidgets.checkStatus").toString();
        if ((status != "pass" && status != "fail")
            || window.property("wavewidgets.checkUnavailableCount").toInt() != 0) {
            qCritical() << "Check after re-import:" << status << checkSummary->text();
            return 73;
        }
    }
    qInfo() << operation << "rejected changed FST after metadata, re-imported"
            << window.property("wavewidgets.fstLoadedSignalCount").toInt()
            << "signals, comparison" << compare << "checks" << window.property("wavewidgets.checkStatus").toString();
    return 0;
}

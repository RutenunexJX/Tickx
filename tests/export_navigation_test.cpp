#include "main_window.h"
#include "wave_canvas.h"
#include "wave/export.h"
#include "wave/project_io.h"
#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QImage>
#include <QLabel>
#include <QPainter>
#include <QPushButton>
#include <QSettings>
#include <QStatusBar>
#include <QSvgRenderer>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <algorithm>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

namespace {
QByteArray fileBytes(const QString& path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray{};
}

QImage rasterizeSvg(const QByteArray& bytes)
{
    QSvgRenderer renderer(bytes);
    if (!renderer.isValid()) return {};
    QImage image(renderer.viewBox().size(), QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    renderer.render(&painter);
    return image;
}

wave::Project fixture(int count)
{
    wave::Project p;
    p.id = "waveform-export"; p.name = "Timing"; p.timeBase = {1000};
    wave::Scenario s; s.id = "scenario"; s.name = "Signals"; s.duration = 100;
    for (int i = 0; i < count; ++i) {
        if (i % 20 == 0) {
            wave::Lane group; group.id = "group-" + std::to_string(i / 20);
            group.name = "GROUP_" + std::to_string(i / 20); group.kind = wave::LaneKind::Group;
            s.lanes.push_back(group);
        }
        wave::Lane lane;
        lane.id = "signal-" + std::to_string(i);
        lane.name = QString("SIGNAL_%1").arg(i, 3, 10, QLatin1Char('0')).toStdString();
        lane.groupId = "group-" + std::to_string(i / 20);
        lane.color = "#207080";
        lane.segments = {{lane.id + "-0", 0, 20, "0", {}},
                         {lane.id + "-1", 20, 60, "1", {}},
                         {lane.id + "-2", 60, 100, "0", {}}};
        s.lanes.push_back(lane);
    }
    wave::Marker m; m.id = "marker"; m.name = "MARKER_ALL"; m.start = 0; m.end = 100;
    m.kind = wave::MarkerKind::Interval; s.markers.push_back(m);
    p.scenarios.push_back(s);
    return p;
}
}

bool exportTo(wave::MainWindow& window, QAction* action, const QDir& output)
{
    bool directoryAccepted = false;
    QTimer::singleShot(0, &window, [&] {
        auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
        if (!dialog) return;
        auto* buttons = dialog->findChild<QDialogButtonBox*>();
        if (dialog->objectName() != "ExportOptionsDialog" || !buttons) { dialog->reject(); return; }
        QTimer::singleShot(0, &window, [&] {
            auto* active = QApplication::activeModalWidget();
            if (auto* picker = qobject_cast<QFileDialog*>(active)) {
                picker->setDirectory(output.absolutePath());
                picker->selectFile(output.absolutePath());
                directoryAccepted = QMetaObject::invokeMethod(picker, "accept");
            } else if (active) active->close();
        });
        buttons->button(QDialogButtonBox::Ok)->click();
    });
    action->trigger();
    return directoryAccepted;
}

class ExportNavigationTest final : public QObject {
    Q_OBJECT
private slots:
    void imageAppearance_data()
    {
        QTest::addColumn<QString>("preset");
        QTest::addColumn<bool>("dark");
        const auto presets = wave::signalStylePresetIds();
        QCOMPARE(presets.size(), 10);
        for (const auto& preset : presets) {
            QTest::newRow(qPrintable(preset + "-light")) << preset << false;
            QTest::newRow(qPrintable(preset + "-dark")) << preset << true;
        }
    }

    void imageAppearance()
    {
        QFETCH(QString, preset);
        QFETCH(bool, dark);
        auto p = wave::makeDemonstrationProject();
        auto& s = p.scenarios.front();
        wave::SignalStyleSettings settings;
        settings.preset = preset;
        wave::storeSignalStyleSettings(p.extensions, settings);
        auto bus = std::find_if(s.lanes.begin(), s.lanes.end(), [](const wave::Lane& lane) {
            return lane.kind == wave::LaneKind::Bus && !lane.segments.empty();
        });
        QVERIFY(bus != s.lanes.end());
        wave::SignalStyleSettings override;
        override.fill = QColor("#fa8911");
        override.stroke = 3.25;
        wave::storeSignalStyleSettings(bus->extensions, override);
        wave::ExportOptions options;
        options.width = 920;
        options.pngDpi = 96;
        options.colorScheme = dark ? wave::WaveformColorScheme::Dark : wave::WaveformColorScheme::Light;
        const auto result = wave::generateArtifactBundle(p, s, options);
        QVERIFY2(result.ok(), qPrintable(result.error));
        const auto png = QImage::fromData(result.artifacts->png, "PNG");
        const auto svg = rasterizeSvg(result.artifacts->svg);
        QVERIFY(!png.isNull() && !svg.isNull());
        QCOMPARE(svg.size(), png.size());
        const auto background = wave::resolvedSignalBackground(&p, options.colorScheme);
        const auto signal = wave::resolvedSignalStyle(&p, *bus, options.colorScheme);
        for (const auto& image : {svg, png}) {
            QCOMPARE(image.pixelColor(2, 2), background.theme.canvas);
            QCOMPARE(image.pixelColor(19, 64), background.theme.panel);
            // These flat interiors survive vector rasterization and antialiasing.
            bool sawFill = false, sawBand = false;
            for (int y = 60; y < image.height()-15 && !(sawFill && sawBand); y += 2) {
                for (int x = 195; x < image.width()-15; x += 2) {
                    const auto pixel = image.pixelColor(x, y);
                    sawFill |= pixel == override.fill;
                    sawBand |= pixel == background.cycleBand;
                }
            }
            QVERIFY(sawFill);
            QVERIFY(sawBand);
        }
        QVERIFY(result.artifacts->svg.contains(signal.color.name().toLatin1()));
        QVERIFY(result.artifacts->svg.contains("stroke-width=\"3.25\""));
    }

    void existingOutputDirectory()
    {
        const auto project = wave::makeDemonstrationProject();
        const auto result = wave::generateArtifactBundle(project, project.scenarios.front());
        QVERIFY2(result.ok(), qPrintable(result.error));
        QTemporaryDir output;
        QVERIFY(output.isValid());
        QFile oldFile(output.filePath("scenario.pdf"));
        QVERIFY(oldFile.open(QIODevice::WriteOnly));
        QCOMPARE(oldFile.write("previous export"), 15);
        oldFile.close();
        QString error;
        QVERIFY(wave::writeArtifactBundleAtomic(*result.artifacts, output.path(), "scenario", &error));
        QCOMPARE(fileBytes(oldFile.fileName()), QByteArray("previous export"));

#ifdef Q_OS_WIN
        const auto pngPath = output.filePath("scenario.png");
        wave::ExportOptions options;
        options.width = 840;
        const auto replacement = wave::generateArtifactBundle(project, project.scenarios.front(), options);
        QVERIFY2(replacement.ok(), qPrintable(replacement.error));
        QVERIFY(replacement.artifacts->svg != result.artifacts->svg);
        QVERIFY(replacement.artifacts->png != result.artifacts->png);
        const auto locked = CreateFileW(reinterpret_cast<LPCWSTR>(pngPath.utf16()), GENERIC_READ,
            FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        QVERIFY(locked != INVALID_HANDLE_VALUE);
        const bool replaced = wave::writeArtifactBundleAtomic(*replacement.artifacts, output.path(), "scenario", &error);
        CloseHandle(locked);
        QVERIFY(!replaced);
        QVERIFY2(error.startsWith(QStringLiteral("Cannot replace %1:").arg(pngPath)), qPrintable(error));
        QCOMPARE(fileBytes(output.filePath("scenario.svg")), result.artifacts->svg);
        QCOMPARE(fileBytes(pngPath), result.artifacts->png);
        QVERIFY2(wave::writeArtifactBundleAtomic(*replacement.artifacts, output.path(), "scenario", &error),
                 qPrintable(error));
        QCOMPARE(fileBytes(output.filePath("scenario.svg")), replacement.artifacts->svg);
        QCOMPARE(fileBytes(pngPath), replacement.artifacts->png);
#endif

        QFile previousSvg(output.filePath("blocked.svg"));
        QVERIFY(previousSvg.open(QIODevice::WriteOnly));
        QCOMPARE(previousSvg.write("existing image"), 14);
        previousSvg.close();
        QVERIFY(QDir(output.path()).mkdir("blocked.png"));
        QVERIFY(!wave::writeArtifactBundleAtomic(*result.artifacts, output.path(), "blocked", &error));
        QVERIFY(!error.isEmpty());
        QCOMPARE(fileBytes(previousSvg.fileName()), QByteArray("existing image"));
    }

    void collidingScenarioImages_data()
    {
        QTest::addColumn<QString>("first");
        QTest::addColumn<QString>("second");
        QTest::newRow("punctuation") << "A / B" << "A ? B";
        QTest::newRow("non-ascii") << QStringLiteral("上电") << QStringLiteral("复位");
        QTest::newRow("same-title") << "Reset" << "Reset";
    }

    void collidingScenarioImages()
    {
        QFETCH(QString, first);
        QFETCH(QString, second);
        auto project = fixture(3);
        auto& a = project.scenarios.front();
        a.name = first.toStdString();
        a.id = "node-a";
        auto b = a;
        b.name = second.toStdString();
        b.id = "node-b";
        b.lanes.back().name = "SECOND_SIGNAL";
        QTemporaryDir directory;
        QString error;
        const auto exportOne = [&](const wave::Scenario& scenario) {
            auto bundle = wave::generateArtifactBundle(project, scenario);
            if (!bundle.ok() || !wave::writeArtifactBundleAtomic(*bundle.artifacts, directory.path(),
                    wave::scenarioImageBaseName(scenario), &error)) return wave::ArtifactBundle{};
            return std::move(*bundle.artifacts);
        };
        const auto original = exportOne(a);
        QVERIFY2(!original.png.isEmpty(), qPrintable(error));
        const QDir out(directory.path());
        const auto aStem = wave::scenarioImageBaseName(a);
        const auto other = exportOne(b);
        QVERIFY2(!other.png.isEmpty(), qPrintable(error));
        QStringList svgs = out.entryList({"*.svg"}, QDir::Files);
        QCOMPARE(svgs.size(), 2);
        QCOMPARE(out.entryList({"*.png"}, QDir::Files).size(), 2);
        QVERIFY(svgs.removeOne(aStem + ".svg"));
        const auto bStem = QFileInfo(svgs.front()).completeBaseName();
        QCOMPARE(fileBytes(out.filePath(aStem + ".svg")), original.svg);
        QCOMPARE(fileBytes(out.filePath(aStem + ".png")), original.png);
        QCOMPARE(fileBytes(out.filePath(bStem + ".svg")), other.svg);
        QCOMPARE(fileBytes(out.filePath(bStem + ".png")), other.png);
        QVERIFY(other.svg.contains("SECOND_SIGNAL"));
        QVERIFY(QImage::fromData(original.png) != QImage::fromData(other.png));
        b.lanes.back().name = "SECOND_UPDATED";
        const auto updated = exportOne(b);
        QVERIFY2(!updated.png.isEmpty(), qPrintable(error));
        QCOMPARE(out.entryList(QDir::Files).size(), 4);
        QCOMPARE(fileBytes(out.filePath(bStem + ".svg")), updated.svg);
        QCOMPARE(fileBytes(out.filePath(bStem + ".png")), updated.png);
        QCOMPARE(fileBytes(out.filePath(aStem + ".svg")), original.svg);
        QCOMPARE(fileBytes(out.filePath(aStem + ".png")), original.png);
    }

    void exportTwoScenariosFromEditor()
    {
        QTemporaryDir directory;
        auto project = fixture(3);
        project.scenarios.front().name = "Power / Reset";
        auto second = project.scenarios.front();
        second.id = "reset";
        second.name = "Power ? Reset";
        second.lanes.back().name = "RESET_ONLY";
        project.scenarios.push_back(second);
        wave::MainWindow window(project, {});
        window.show();
        auto* selector = window.findChild<QComboBox*>("WaveformSelector");
        auto* action = window.findChild<QAction*>("ExportImagesAction");
        QVERIFY(directory.isValid() && selector && action);
        const QDir out(directory.path());
        selector->setCurrentIndex(0);
        QVERIFY(exportTo(window, action, out));
        QVERIFY(window.statusBar()->currentMessage().contains("Power_Reset.svg"));
        QVERIFY(window.statusBar()->currentMessage().contains("Power_Reset.png"));
        const auto svg = fileBytes(out.filePath("Power_Reset.svg"));
        const auto png = fileBytes(out.filePath("Power_Reset.png"));
        QVERIFY(svg.contains("Power / Reset") && !QImage::fromData(png).isNull());
        selector->setCurrentIndex(1);
        QVERIFY(exportTo(window, action, out));
        auto files = out.entryList({"*.svg"}, QDir::Files);
        QCOMPARE(files.size(), 2);
        QCOMPARE(out.entryList({"*.png"}, QDir::Files).size(), 2);
        QVERIFY(files.removeOne("Power_Reset.svg"));
        QVERIFY(fileBytes(out.filePath(files.front())).contains("RESET_ONLY"));
        const auto otherPng = QFileInfo(files.front()).completeBaseName() + ".png";
        QVERIFY(window.statusBar()->currentMessage().contains(files.front()));
        QVERIFY(window.statusBar()->currentMessage().contains(otherPng));
        const auto other = QImage(out.filePath(otherPng));
        QVERIFY(!other.isNull() && other != QImage::fromData(png));
        QCOMPARE(fileBytes(out.filePath("Power_Reset.svg")), svg);
        QCOMPARE(fileBytes(out.filePath("Power_Reset.png")), png);
    }

    void exportFromCurrentEditorStyle()
    {
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        const auto project = wave::makeDemonstrationProject();
        const QString projectPath = temporary.filePath("original.wave.json");
        QVERIFY(wave::saveProjectFileAtomic(project, projectPath));
        const auto originalFile = fileBytes(projectPath);
        wave::MainWindow window(project, projectPath);
        window.resize(1100, 700);
        window.show();
        auto* canvas = window.findChild<wave::WaveCanvas*>();
        auto* styles = window.findChild<QAction*>("SignalStyleDefaultsAction");
        auto* exportImages = window.findChild<QAction*>("ExportImagesAction");
        QVERIFY(canvas && styles && exportImages);
        const auto evidence = qEnvironmentVariable("TICKX_IMAGE_EXPORT_EVIDENCE");
        for (const auto& preset : wave::signalStylePresetIds()) {
            bool styleAccepted = false;
            QTimer::singleShot(0, &window, [&] {
                auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
                if (!dialog) return;
                auto* combo = dialog->findChild<QComboBox*>("SignalStylePreset");
                auto* buttons = dialog->findChild<QDialogButtonBox*>();
                if (!combo || !buttons || combo->findData(preset) < 0) { dialog->reject(); return; }
                combo->setCurrentIndex(combo->findData(preset));
                styleAccepted = true;
                buttons->button(QDialogButtonBox::Ok)->click();
            });
            styles->trigger();
            QVERIFY2(styleAccepted, qPrintable(preset));
            QCOMPARE(wave::signalStyleSettings(window.project().extensions).preset, preset);
            const QDir output(evidence.isEmpty() ? temporary.filePath(preset) : QDir(evidence).filePath(preset));
            QVERIFY(QDir().mkpath(output.absolutePath()));
            QVERIFY(exportTo(window, exportImages, output));
            QCOMPARE(output.entryList(QDir::Files, QDir::Name),
                     QStringList({"Request_acknowledge.png", "Request_acknowledge.svg"}));
            const QImage png(output.filePath("Request_acknowledge.png"));
            const auto svg = rasterizeSvg(fileBytes(output.filePath("Request_acknowledge.svg")));
            const auto expected = wave::resolvedSignalBackground(
                &window.project(), wave::waveformColorScheme(canvas->palette())).theme.canvas;
            QVERIFY(!svg.isNull() && !png.isNull());
            QCOMPARE(png.pixelColor(2, 2), expected);
            QCOMPARE(svg.pixelColor(2, 2), expected);
            QCOMPARE(png.width(), svg.width()*2);
            QCOMPARE(fileBytes(projectPath), originalFile);
            if (!evidence.isEmpty() && preset == "blueprint")
                QVERIFY(window.grab().save(QDir(evidence).filePath("blueprint-editor.png")));
        }
    }

    void edgeFeedback()
    {
        auto p = fixture(1);
        wave::MainWindow window(p);
        window.resize(1100, 700); window.show(); window.activateWindow();
        auto* canvas = window.findChild<wave::WaveCanvas*>();
        QVERIFY(canvas);
        canvas->revealLocation("signal-0", 100); canvas->setFocus();
        QTRY_VERIFY(canvas->hasFocus());
        const auto original = window.project();
        QTest::keyClick(canvas, Qt::Key_Right, Qt::ControlModifier);
        QCOMPARE(canvas->cursorTick(), wave::Tick(100));
        auto* notice = window.findChild<QWidget*>("WaveNotification");
        QVERIFY(notice); QVERIFY(notice->isVisible());
        QVERIFY(notice->accessibleDescription().contains("No later edge"));
        QVERIFY(notice->accessibleDescription().contains("SIGNAL_000"));
        QCOMPARE(QApplication::focusWidget(), canvas);
        auto directory = qEnvironmentVariable("WAVE_ISSUE61_EVIDENCE_DIR");
        if (!directory.isEmpty()) {
            QVERIFY(QDir().mkpath(directory));
            QVERIFY(window.grab().save(directory + "/no-later-edge.png"));
        }
        QTest::keyClick(canvas, Qt::Key_Left, Qt::ControlModifier);
        QVERIFY(canvas->cursorTick() < 100);
        QVERIFY(!notice->accessibleDescription().contains("No later edge"));
        canvas->revealLocation("signal-0", 0);
        QTest::keyClick(canvas, Qt::Key_Left, Qt::ControlModifier);
        QCOMPARE(canvas->cursorTick(), wave::Tick(0));
        QVERIFY(notice->isVisible());
        QVERIFY(notice->accessibleDescription().contains("No earlier edge"));
        if (!directory.isEmpty()) QVERIFY(window.grab().save(directory + "/no-earlier-edge.png"));
        QTest::keyClick(canvas, Qt::Key_Right, Qt::ControlModifier);
        QCOMPARE(canvas->cursorTick(), wave::Tick(20));
        QVERIFY(!notice->accessibleDescription().contains("No earlier edge"));
        QVERIFY(window.project() == original);
        QCOMPARE(QApplication::focusWidget(), canvas);
        if (!directory.isEmpty()) QVERIFY(window.grab().save(directory + "/navigation-resumed.png"));
    }
};
int main(int argc, char** argv)
{
    QTemporaryDir profile;
    qputenv("WAVEWORKBENCH_SETTINGS_DIR", profile.path().toUtf8());
    qputenv("WAVEWORKBENCH_RECOVERY_DIR", (profile.path() + "/recovery").toUtf8());
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, profile.path());
    QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    QApplication app(argc, argv);
    QApplication::setQuitOnLastWindowClosed(false);
    ExportNavigationTest test;
    return QTest::qExec(&test, argc, argv);
}
#include "export_navigation_test.moc"

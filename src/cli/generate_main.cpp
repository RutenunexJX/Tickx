#include "wave/export.h"
#include "wave/project_io.h"

#include "scenario_selection.h"

#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QStringList>

#include <iostream>
#include <optional>

namespace {

void printUsage()
{
    std::cerr
        << "Usage: wave-generate <project.wave.json> <output-directory> "
           "[--scenario=SELECTOR | legacy-scenario-id] [--images-only]\n";
}

QString firstLegacyArtifact(const QDir& directory, const QString& baseName)
{
    const QStringList names{
        baseName + QStringLiteral("_tb.sv"),
        baseName + QStringLiteral("_assertions.sv"),
        QStringLiteral("test_") + baseName + QStringLiteral(".py"),
        baseName + QStringLiteral(".pdf"),
        baseName + QStringLiteral(".wavedrom.json"),
    };
    for (const auto& name : names) {
        if (QFileInfo(directory.filePath(name)).isFile()) return name;
    }
    return {};
}

} // namespace

int main(int argc, char* argv[])
{
    QGuiApplication application(argc, argv);
    QCoreApplication::setApplicationName(QStringLiteral("wave-generate"));
    const auto arguments = application.arguments();
    if (arguments.size() < 3) {
        printUsage();
        return 1;
    }

    std::optional<QString> scenarioSelector;
    std::optional<QString> legacyScenarioId;
    bool imagesOnly = false;
    for (int index = 3; index < arguments.size(); ++index) {
        const auto& argument = arguments[index];
        if (argument.startsWith(QStringLiteral("--scenario="))) {
            if (scenarioSelector) {
                std::cerr << "--scenario may be specified only once.\n";
                return 2;
            }
            scenarioSelector =
                argument.mid(QStringLiteral("--scenario=").size());
        } else if (argument == QStringLiteral("--images-only")) {
            imagesOnly = true;
        } else if (argument.startsWith(QStringLiteral("--"))) {
            std::cerr << "Unknown option: "
                      << argument.toStdString() << '\n';
            return 2;
        } else if (legacyScenarioId) {
            std::cerr << "Only one legacy scenario ID may be specified.\n";
            return 2;
        } else {
            legacyScenarioId = argument;
        }
    }
    if (scenarioSelector && legacyScenarioId) {
        std::cerr
            << "Use either --scenario or the legacy positional scenario ID, not both.\n";
        return 2;
    }
    if (!scenarioSelector && legacyScenarioId) {
        scenarioSelector = legacyScenarioId;
    }

    const auto projectPath = QFileInfo(arguments[1]).absoluteFilePath();
    const auto outputDirectory = QFileInfo(arguments[2]).absoluteFilePath();
    const auto loadResult = wave::loadProjectFile(projectPath);
    if (!loadResult.ok()) {
        std::cerr << loadResult.error.toStdString() << '\n';
        return 2;
    }
    const auto& project = *loadResult.project;
    QString scenarioError;
    const auto scenarioIndex =
        wave::cli::resolveScenarioIndex(
            project,
            scenarioSelector,
            scenarioError);
    if (!scenarioIndex) {
        std::cerr << scenarioError.toStdString() << '\n';
        return 2;
    }
    const auto& scenario =
        project.scenarios.at(*scenarioIndex);

    auto baseName =
        QString::fromStdString(
            wave::sanitizeIdentifier(scenario.name));
    if (baseName.isEmpty()) {
        baseName =
            QString::fromStdString(
                wave::sanitizeIdentifier(scenario.id));
    }
    if (!imagesOnly) {
        const auto legacyFile = firstLegacyArtifact(QDir(outputDirectory), baseName);
        if (!legacyFile.isEmpty()) {
            std::cerr << "Output directory contains " << legacyFile.toStdString()
                      << ", a filename used by earlier Tickx exports. Choose a new directory "
                         "or pass --images-only to update just the SVG and PNG.\n";
            return 4;
        }
    }

    wave::ExportOptions options;
    options.colorScheme = wave::appearance::colorScheme(application.palette());
    const auto result =
        wave::generateArtifactBundle(project, scenario, options);
    if (!result.ok()) {
        if (!result.error.isEmpty()) {
            std::cerr << result.error.toStdString() << '\n';
        }
        return 3;
    }

    QString writeError;
    if (!wave::writeArtifactBundleAtomic(
            *result.artifacts,
            outputDirectory,
            baseName,
            &writeError)) {
        std::cerr << writeError.toStdString() << '\n';
        return 4;
    }
    std::cout << "Exported SVG and PNG images for "
              << scenario.name << " (" << scenario.id << ") in "
              << QDir(outputDirectory).absolutePath().toStdString() << '\n';
    return 0;
}

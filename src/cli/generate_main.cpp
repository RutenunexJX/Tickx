#include "wave/export.h"
#include "wave/project_io.h"

#include "scenario_selection.h"

#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>

#include <iostream>
#include <optional>

namespace {

void printUsage()
{
    std::cerr
        << "Usage: wave-generate <project.wave.json> <output-directory> "
           "[--scenario=SELECTOR | legacy-scenario-id] [--images-only]\n";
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
            continue; // Existing scripts may still request the default image format.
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

    const auto baseName = wave::scenarioImageBaseName(scenario);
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
    wave::ImageOutputPaths written;
    if (!wave::writeArtifactBundleAtomic(
            *result.artifacts,
            outputDirectory,
            baseName,
            &writeError,
            &written)) {
        std::cerr << writeError.toStdString() << '\n';
        return 4;
    }
    std::cout << "Exported SVG and PNG images for "
              << scenario.name << " (" << scenario.id << ") in "
              << QDir(outputDirectory).absolutePath().toStdString() << '\n'
              << "SVG: " << written.svg.toStdString() << '\n'
              << "PNG: " << written.png.toStdString() << '\n';
    return 0;
}

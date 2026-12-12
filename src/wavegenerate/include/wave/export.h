#pragma once

#include "wave/appearance.h"

#include <QByteArray>
#include <QString>

#include <optional>

namespace wave {

[[nodiscard]] std::string sanitizeIdentifier(std::string_view source);
[[nodiscard]] QString scenarioImageBaseName(const Scenario& scenario);

struct ExportOptions {
    std::optional<Tick> start;
    std::optional<Tick> end;
    int width{1600};
    int laneHeight{52};
    int pngDpi{192};
    WaveformColorScheme colorScheme{WaveformColorScheme::Light};
    std::string gridClockDomainId;
    bool includeRelations{true};
    bool includeMarkers{true};
    bool includeAnnotations{true};
};

struct ArtifactBundle {
    QByteArray svg;
    QByteArray png;
    QByteArray scenarioKey{};
};

struct ArtifactBundleResult {
    std::optional<ArtifactBundle> artifacts;
    QString error;

    [[nodiscard]] bool ok() const noexcept;
};

[[nodiscard]] QByteArray renderWaveformSvg(
    const Project& project,
    const Scenario& scenario,
    const ExportOptions& options,
    QString* error = nullptr);

[[nodiscard]] QByteArray renderWaveformPng(
    const Project& project,
    const Scenario& scenario,
    const ExportOptions& options,
    QString* error = nullptr);

[[nodiscard]] ArtifactBundleResult generateArtifactBundle(
    const Project& project,
    const Scenario& scenario,
    const ExportOptions& options = {});

struct ImageOutputPaths {
    QString svg;
    QString png;
};

[[nodiscard]] bool writeArtifactBundleAtomic(
    const ArtifactBundle& artifacts,
    const QString& directory,
    const QString& baseName,
    QString* error = nullptr,
    ImageOutputPaths* written = nullptr);

} // namespace wave

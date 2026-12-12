#pragma once

#include "wave/export.h"

#include <functional>

namespace wave::detail {

QByteArray imageOwnerMark(const QByteArray& key, const QByteArray& pngHash, const QByteArray& svgBodyHash);

enum class CommittedImage { Svg, Png };
// Allows the storage regression tests to interrupt the real commit at either file boundary.
bool writeImagePair(const ArtifactBundle& artifacts, const QString& directory, const QString& baseName,
                    QString* error, const std::function<void(CommittedImage)>& afterCommit = {},
                    ImageOutputPaths* written = nullptr);

} // namespace wave::detail

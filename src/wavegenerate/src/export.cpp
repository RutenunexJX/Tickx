#include "wave/export.h"
#include "wave/waveform_painter.h"

#include <QBuffer>
#include <QColor>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFont>
#include <QFontMetrics>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLockFile>
#include <QPainter>
#include <QPolygonF>
#include <QSaveFile>
#include <QSvgGenerator>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <limits>
#include <set>
#include <unordered_map>

namespace wave {
namespace {

constexpr int kRulerHeight = 44;
constexpr int kOuterMargin = 14;
// Keep offscreen clock edges representable when converting a very narrow time range to pixels.
constexpr long double kOffscreenPixelLimit = 1L << 24;

struct NormalizedRange {
    Tick start;
    Tick end;
};

std::optional<NormalizedRange> normalizeRange(
    const Project& project,
    const Scenario& scenario,
    const ExportOptions& options,
    QString* error)
{
    for (const auto& clock : project.clockDomains) {
        if (!clockHighTicks(clock.period, clock.dutyCycle)
            && std::any_of(scenario.lanes.begin(), scenario.lanes.end(), [&](const Lane& lane) {
                return lane.kind == LaneKind::Clock && lane.clockDomainId == clock.id;
            })) {
            if (error) *error = QStringLiteral("Clock %1 needs at least one high tick and one low tick.")
                                    .arg(QString::fromStdString(clock.name));
            return std::nullopt;
        }
    }
    const auto start = options.start.value_or(0);
    const auto end = options.end.value_or(scenario.duration);
    if (start < 0 || end <= start || end > scenario.duration) {
        if (error) {
            *error = QStringLiteral("Export range must satisfy 0 <= start < end <= scenario duration");
        }
        return std::nullopt;
    }
    if (options.width < 480 || options.laneHeight < 28 || options.pngDpi < 72) {
        if (error) *error = QStringLiteral("Export dimensions or DPI are invalid");
        return std::nullopt;
    }
    return NormalizedRange{start, end};
}

Tick niceTickStep(const Tick duration, const int width)
{
    if (duration <= 0 || width <= 0) return 1;
    const auto raw = static_cast<double>(duration) / std::max(1.0, width / 110.0);
    const auto exponent = std::floor(std::log10(std::max(1.0, raw)));
    const auto magnitude = std::pow(10.0, exponent);
    const auto normalized = raw / magnitude;
    const auto multiplier = normalized <= 1.0 ? 1.0
        : normalized <= 2.0             ? 2.0
        : normalized <= 5.0             ? 5.0
                                         : 10.0;
    return std::max<Tick>(1, static_cast<Tick>(std::llround(multiplier * magnitude)));
}

std::vector<const Lane*> visibleLanes(const Scenario& scenario)
{
    std::vector<const Lane*> lanes;
    for (const auto& lane : scenario.lanes) {
        if (lane.visible && lane.kind != LaneKind::Group) lanes.push_back(&lane);
    }
    return lanes;
}

class ImageRenderer {
public:
    ImageRenderer(
        const Project& project,
        const Scenario& scenario,
        const ExportOptions& options,
        const NormalizedRange range)
        : project_(project)
        , scenario_(scenario)
        , options_(options)
        , range_(range)
        , lanes_(visibleLanes(scenario))
        , background_(appearance::background(&project, options.colorScheme))
    {
    }

    [[nodiscard]] int preferredHeight() const
    {
        return kOuterMargin * 2 + kRulerHeight
            + static_cast<int>(lanes_.size()) * options_.laneHeight;
    }

    void render(QPainter& painter, const QSize& size)
    {
        painter.save();
        painter.setRenderHint(QPainter::Antialiasing, true);
        const auto& theme = background_.theme;
        painter.fillRect(QRect(QPoint(0, 0), size), theme.canvas);
        const QFont baseFont(QStringLiteral("Segoe UI"), 9);
        painter.setFont(baseFont);

        const QFontMetrics metrics(baseFont, painter.device());
        int longestName = 0;
        for (const auto* lane : lanes_) {
            longestName = std::max(
                longestName,
                metrics.horizontalAdvance(QString::fromStdString(lane->name)));
        }
        const auto headerWidth = std::clamp(
            longestName + 34, 170, std::max(170, size.width() / 2));
        const QRect plotRect(
            kOuterMargin + headerWidth,
            kOuterMargin + kRulerHeight,
            std::max(1, size.width() - headerWidth - kOuterMargin * 2),
            std::max(1, size.height() - kRulerHeight - kOuterMargin * 2));
        const auto scale = static_cast<double>(plotRect.width())
            / static_cast<double>(range_.end - range_.start);
        const auto xAt = [&](Tick tick) {
            const auto x = plotRect.left() + (static_cast<long double>(tick) - range_.start) * scale;
            return static_cast<int>(std::llround(std::clamp(x, -kOffscreenPixelLimit, kOffscreenPixelLimit)));
        };
        const ClockDomain* clock = findClock(project_, options_.gridClockDomainId);
        if (!clock || !clock->isValid()) {
            clock = nullptr;
            for (const auto* lane : lanes_) {
                if (lane->kind != LaneKind::Clock) continue;
                const auto* candidate = findClock(project_, lane->clockDomainId);
                if (candidate && candidate->isValid()) {
                    clock = candidate;
                    break;
                }
            }
        }
        const auto [major, minor, anchor, first] = waveformGrid(clock, range_.start,
            niceTickStep(range_.end - range_.start, plotRect.width()), scale);
        painter.fillRect(QRect(plotRect.left(), kOuterMargin, plotRect.width(), kRulerHeight), theme.raised);
        if (background_.cycleBand.isValid()) {
            for (auto tick = first; tick < range_.end;) {
                const auto next = tick > std::numeric_limits<Tick>::max() - minor
                    ? range_.end : std::min(tick + minor, range_.end);
                if (((tick - anchor) / minor) % 2 != 0) {
                    const auto left = xAt(std::max(tick, range_.start));
                    painter.fillRect(QRect(left, plotRect.top(), xAt(next) - left, plotRect.height()), background_.cycleBand);
                }
                tick = next;
            }
        }
        const WaveformPainter waveform{&project_, theme, options_.colorScheme, scale, xAt};

        if (options_.includeMarkers) {
            for (const auto& marker : scenario_.markers) {
                if (marker.end < range_.start || marker.start > range_.end) continue;
                const auto left = xAt(std::max(marker.start, range_.start));
                const auto right = xAt(std::min(marker.end, range_.end));
                QColor color = marker.kind == MarkerKind::Error
                    ? theme.error
                    : theme.warning;
                auto fill = color;
                fill.setAlpha(22);
                if (right > left) {
                    painter.fillRect(
                        QRect(left, plotRect.top(), right - left, plotRect.height()),
                        fill);
                }
                painter.setPen(QPen(color, 1.0, Qt::DashLine));
                painter.drawLine(left, plotRect.top(), left, plotRect.bottom());
                if (right > left) painter.drawLine(right, plotRect.top(), right, plotRect.bottom());
                if (options_.includeAnnotations) {
                    painter.setPen(color);
                    const auto annotationFont = painter.font();
                    auto markerFont = annotationFont;
                    markerFont.setPointSize(7);
                    painter.setFont(markerFont);
                    painter.drawText(
                        QRect(
                            left + 3,
                            kOuterMargin + kRulerHeight / 2,
                            180,
                            kRulerHeight / 2 - 2),
                        Qt::AlignLeft | Qt::AlignVCenter,
                        QString::fromStdString(marker.name));
                    painter.setFont(annotationFont);
                }
            }
        }

        std::vector<int> majorGridX;
        painter.setFont(QFont(QStringLiteral("Segoe UI"), 8));
        for (auto tick = first; tick <= range_.end;) {
            if (tick >= range_.start) {
                const auto x = xAt(tick);
                const auto isMajor = (tick - anchor) % major == 0;
                if (isMajor) majorGridX.push_back(x);
                painter.setPen(QPen(isMajor ? theme.gridMajor : theme.gridMinor, 1,
                                    isMajor ? Qt::SolidLine : background_.minorGrid));
                painter.drawLine(
                    x,
                    isMajor ? kOuterMargin + kRulerHeight - 9 : kOuterMargin + kRulerHeight - 5,
                    x,
                    plotRect.bottom());
                if (isMajor) {
                    painter.setPen(theme.mutedText);
                    const auto label = QString::fromStdString(
                        formatTick(tick, project_.timeBase));
                    const auto labelWidth = painter.fontMetrics().horizontalAdvance(label) + 10;
                    const auto labelLeft = std::clamp(
                        x - labelWidth / 2,
                        plotRect.left(),
                        std::max(plotRect.left(), plotRect.right() - labelWidth));
                    painter.drawText(
                        QRect(labelLeft, kOuterMargin, labelWidth, kRulerHeight / 2 + 2),
                        Qt::AlignHCenter | Qt::AlignVCenter,
                        label);
                }
            }
            if (tick > std::numeric_limits<Tick>::max() - minor) break;
            tick += minor;
        }

        painter.setFont(baseFont);
        std::unordered_map<std::string_view, std::vector<const Event*>> eventsByLane;
        if (!scenario_.events.empty()) {
            eventsByLane.reserve(lanes_.size());
            for (const auto* lane : lanes_) eventsByLane.try_emplace(lane->id);
            for (const auto& event : scenario_.events) {
                if (event.tick < range_.start || event.tick > range_.end) continue;
                const auto row = eventsByLane.find(event.laneId);
                if (row != eventsByLane.end()) row->second.push_back(&event);
            }
        }
        const bool drawRelations = options_.includeRelations && !scenario_.relations.empty();
        std::unordered_map<std::string_view, QPoint> eventPoints;
        for (std::size_t laneIndex = 0; laneIndex < lanes_.size(); ++laneIndex) {
            const auto& lane = *lanes_[laneIndex];
            const auto top = plotRect.top() + static_cast<int>(laneIndex) * options_.laneHeight;
            const QRect rowRect(
                kOuterMargin,
                top,
                size.width() - kOuterMargin * 2,
                options_.laneHeight);
            const QRect waveRect(plotRect.left(), top, plotRect.width(), options_.laneHeight);
            painter.fillRect(QRect(kOuterMargin, top, headerWidth, options_.laneHeight), theme.panel);
            painter.setPen(theme.text);
            painter.drawText(
                QRect(kOuterMargin + 8, top, headerWidth - 16, options_.laneHeight),
                Qt::AlignLeft | Qt::AlignVCenter,
                QString::fromStdString(lane.name));
            paintWaveRuling(painter, waveRect, background_, majorGridX);
            painter.save();
            painter.setClipRect(waveRect);
            waveform.drawLane(painter, lane, waveRect, range_.start, range_.end);
            painter.restore();
            painter.setPen(theme.gridMinor);
            painter.drawLine(rowRect.left(), rowRect.bottom(), rowRect.right(), rowRect.bottom());

            const auto row = eventsByLane.find(lane.id);
            if (row == eventsByLane.end()) continue;
            for (const auto* event : row->second) {
                const QPoint point(xAt(event->tick), top + options_.laneHeight / 2);
                if (drawRelations) eventPoints.emplace(event->id, point);
                const QColor color = event->action == EventAction::Expect
                    ? theme.warning
                    : theme.accent;
                painter.setBrush(color);
                painter.setPen(Qt::white);
                painter.drawPolygon(QPolygon{
                    QPoint(point.x(), point.y() - 5),
                    QPoint(point.x() + 5, point.y()),
                    QPoint(point.x(), point.y() + 5),
                    QPoint(point.x() - 5, point.y()),
                });
            }
        }

        if (options_.includeRelations) {
            painter.setRenderHint(QPainter::Antialiasing, true);
            for (const auto& relation : scenario_.relations) {
                const auto source = eventPoints.find(relation.sourceEventId);
                const auto target = eventPoints.find(relation.targetEventId);
                if (source == eventPoints.end() || target == eventPoints.end()) continue;
                const QColor color = relation.severity == Severity::Error
                    ? theme.error
                    : relation.severity == Severity::Warning
                        ? theme.warning
                        : theme.information;
                painter.setPen(QPen(color, 1.5));
                painter.drawLine(source->second, target->second);
                const auto angle = std::atan2(
                    target->second.y() - source->second.y(),
                    target->second.x() - source->second.x());
                constexpr double length = 8.0;
                constexpr double spread = 0.55;
                const QPointF wingA(
                    target->second.x() - length * std::cos(angle - spread),
                    target->second.y() - length * std::sin(angle - spread));
                const QPointF wingB(
                    target->second.x() - length * std::cos(angle + spread),
                    target->second.y() - length * std::sin(angle + spread));
                painter.setBrush(color);
                painter.drawPolygon(QPolygonF{
                    QPointF(target->second),
                    wingA,
                    wingB,
                });
            }
        }

        painter.setPen(theme.border);
        painter.setBrush(Qt::NoBrush);
        painter.drawRect(
            QRect(
                kOuterMargin,
                kOuterMargin,
                size.width() - kOuterMargin * 2 - 1,
                size.height() - kOuterMargin * 2 - 1));
        painter.restore();
    }

private:
    const Project& project_;
    const Scenario& scenario_;
    const ExportOptions& options_;
    NormalizedRange range_;
    std::vector<const Lane*> lanes_;
    SignalBackgroundStyle background_;
};

bool stageImage(QSaveFile& file, const QByteArray& data, QString* error)
{
    if (file.open(QIODevice::WriteOnly) && file.write(data) == data.size()) return true;
    if (error) *error = QStringLiteral("Cannot write %1: %2").arg(file.fileName(), file.errorString());
    return false;
}

QByteArray imageOwnerMark(const QByteArray& key, const QByteArray& pngHash)
{
    return "<!-- Tickx image pair " + key + ' ' + pngHash + " -->";
}

bool imagePairAvailable(const QDir& output, const QString& stem, const QByteArray& key)
{
    QFile svg(output.filePath(stem + ".svg"));
    QFile png(output.filePath(stem + ".png"));
    if (!svg.exists() && !png.exists()) return true;
    if (!svg.open(QIODevice::ReadOnly)) return false;
    // The marker follows the XML root and identifies both files in the committed pair.
    if (!svg.seek(std::max<qint64>(0, svg.size() - 180))) return false;
    const auto ending = svg.readAll().trimmed();
    if (!png.exists()) return ending.contains("<!-- Tickx image pair " + key + ' ');
    QCryptographicHash hash(QCryptographicHash::Sha256);
    return png.open(QIODevice::ReadOnly) && hash.addData(&png)
        && ending.endsWith(imageOwnerMark(key, hash.result().toHex()));
}

} // namespace

std::string sanitizeIdentifier(const std::string_view source)
{
    std::string result;
    result.reserve(source.size() + 1);
    for (const auto character : source) {
        const auto unsignedCharacter = static_cast<unsigned char>(character);
        if (std::isalnum(unsignedCharacter) || character == '_') {
            if (character != '_' || result.empty() || result.back() != '_') {
                result.push_back(character);
            }
        } else {
            if (result.empty() || result.back() != '_') {
                result.push_back('_');
            }
        }
    }
    while (!result.empty() && result.back() == '_') result.pop_back();
    if (result.empty()) return {};
    if (std::isdigit(static_cast<unsigned char>(result.front()))) {
        result.insert(result.begin(), '_');
    }
    static const std::set<std::string> keywords{
        "always", "assign", "begin", "end", "if", "else", "logic", "module",
        "property", "repeat", "wait", "wire",
    };
    if (keywords.contains(result)) result += "_signal";
    return result;
}

QString scenarioImageBaseName(const Scenario& scenario)
{
    auto name = sanitizeIdentifier(scenario.name);
    if (name.empty()) name = sanitizeIdentifier(scenario.id);
    return name.empty() ? QStringLiteral("scenario") : QString::fromStdString(name);
}

bool ArtifactBundleResult::ok() const noexcept
{
    return artifacts.has_value() && error.isEmpty();
}

QByteArray renderWaveformSvg(
    const Project& project,
    const Scenario& scenario,
    const ExportOptions& options,
    QString* error)
{
    const auto range = normalizeRange(project, scenario, options, error);
    if (!range) return {};
    ImageRenderer renderer(project, scenario, options, *range);
    const QSize size(options.width, std::max(240, renderer.preferredHeight()));
    QByteArray bytes;
    QBuffer buffer(&bytes);
    if (!buffer.open(QIODevice::WriteOnly)) {
        if (error) *error = QStringLiteral("Cannot create SVG buffer");
        return {};
    }
    QSvgGenerator generator;
    generator.setOutputDevice(&buffer);
    generator.setResolution(96);
    generator.setSize(size);
    generator.setViewBox(QRect(QPoint(0, 0), size));
    generator.setTitle(QString::fromStdString(scenario.name));
    generator.setDescription(QStringLiteral("Generated by Tickx"));
    QPainter painter(&generator);
    renderer.render(painter, size);
    if (!painter.end()) {
        if (error) *error = QStringLiteral("SVG painter failed");
        return {};
    }
    return bytes;
}

QByteArray renderWaveformPng(
    const Project& project,
    const Scenario& scenario,
    const ExportOptions& options,
    QString* error)
{
    const auto range = normalizeRange(project, scenario, options, error);
    if (!range) return {};
    ImageRenderer renderer(project, scenario, options, *range);
    const QSize logicalSize(options.width, std::max(240, renderer.preferredHeight()));
    const auto factor = static_cast<double>(options.pngDpi) / 96.0;
    const QSize pixelSize(
        static_cast<int>(std::ceil(logicalSize.width() * factor)),
        static_cast<int>(std::ceil(logicalSize.height() * factor)));
    QImage image(pixelSize, QImage::Format_ARGB32_Premultiplied);
    if (image.isNull()) {
        if (error) *error = QStringLiteral("Cannot allocate the PNG at the requested dimensions");
        return {};
    }
    // Lay out point-sized fonts at the SVG logical resolution; scale the entire drawing once.
    image.setDotsPerMeterX(qRound(96 / 0.0254));
    image.setDotsPerMeterY(qRound(96 / 0.0254));
    QPainter painter(&image);
    painter.scale(factor, factor);
    renderer.render(painter, logicalSize);
    painter.end();
    image.setDotsPerMeterX(qRound(options.pngDpi / 0.0254));
    image.setDotsPerMeterY(qRound(options.pngDpi / 0.0254));

    QByteArray bytes;
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::WriteOnly);
    if (!image.save(&buffer, "PNG")) {
        if (error) *error = QStringLiteral("PNG encoder failed");
        return {};
    }
    return bytes;
}

ArtifactBundleResult generateArtifactBundle(
    const Project& project,
    const Scenario& scenario,
    const ExportOptions& options)
{
    ArtifactBundleResult result;
    ArtifactBundle artifacts;
    artifacts.svg = renderWaveformSvg(project, scenario, options, &result.error);
    if (!result.error.isEmpty()) return result;
    artifacts.png = renderWaveformPng(project, scenario, options, &result.error);
    if (!result.error.isEmpty()) return result;
    const QJsonArray identity{QString::fromStdString(project.id), QString::fromStdString(scenario.id)};
    artifacts.scenarioKey = QCryptographicHash::hash(QJsonDocument(identity).toJson(QJsonDocument::Compact),
                                                     QCryptographicHash::Sha256).toHex();
    const auto pngHash = QCryptographicHash::hash(artifacts.png, QCryptographicHash::Sha256).toHex();
    artifacts.svg += imageOwnerMark(artifacts.scenarioKey, pngHash) + '\n';
    result.artifacts = std::move(artifacts);
    return result;
}

bool writeArtifactBundleAtomic(
    const ArtifactBundle& artifacts,
    const QString& directory,
    const QString& baseName,
    QString* error)
{
    if (!QDir().mkpath(directory)) {
        if (error) *error = QStringLiteral("Cannot create output directory: %1").arg(directory);
        return false;
    }
    const QDir output(directory);
    QLockFile lock(output.filePath(QStringLiteral(".%1.images.lock").arg(baseName)));
    if (!lock.tryLock()) {
        if (error) *error = QStringLiteral("Cannot lock the image output for %1").arg(baseName);
        return false;
    }
    QString stem = baseName;
    if (!artifacts.scenarioKey.isEmpty()) {
        const auto alternate = baseName + "--" + QString::fromLatin1(artifacts.scenarioKey);
        if (QFileInfo(output.filePath(stem + ".svg")).isDir() || QFileInfo(output.filePath(stem + ".png")).isDir()) {
            if (error) *error = QStringLiteral("An image output path is a directory: %1").arg(stem);
            return false;
        }
        if (QFileInfo::exists(output.filePath(alternate + ".svg"))
            || QFileInfo::exists(output.filePath(alternate + ".png"))
            || !imagePairAvailable(output, stem, artifacts.scenarioKey)) {
            if (!imagePairAvailable(output, alternate, artifacts.scenarioKey)) {
                if (error) *error = QStringLiteral("Existing images have a different origin. Choose another output directory.");
                return false;
            }
            stem = alternate;
        }
    }
    QSaveFile svg(output.filePath(stem + QStringLiteral(".svg")));
    QSaveFile png(output.filePath(stem + QStringLiteral(".png")));
    if (!stageImage(svg, artifacts.svg, error) || !stageImage(png, artifacts.png, error)) return false;
    // A viewer can lock the PNG on Windows after both images have been staged.
    QFile previous(svg.fileName());
    const bool replacingSvg = previous.exists();
    QByteArray previousSvg;
    if (replacingSvg) {
        if (!previous.open(QIODevice::ReadOnly)) {
            if (error) *error = previous.errorString();
            return false;
        }
        previousSvg = previous.readAll();
        if (previous.error() != QFileDevice::NoError) {
            if (error) *error = previous.errorString();
            return false;
        }
        previous.close();
    }
    if (!svg.commit()) {
        if (error) *error = QStringLiteral("Cannot replace %1: %2").arg(svg.fileName(), svg.errorString());
        return false;
    }
    if (png.commit()) return true;

    QSaveFile restore(svg.fileName());
    const bool restored = replacingSvg
        ? stageImage(restore, previousSvg, nullptr) && restore.commit()
        : QFile::remove(svg.fileName());
    if (error) {
        *error = QStringLiteral("Cannot replace %1: %2").arg(png.fileName(), png.errorString());
        if (!restored) *error += QStringLiteral("\nCould not restore %1").arg(svg.fileName());
    }
    return false;
}

} // namespace wave

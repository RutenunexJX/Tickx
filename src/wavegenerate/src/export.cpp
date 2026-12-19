#include "wave/export.h"
#include "wave/waveform_painter.h"
#include "image_pair_transaction.h"

#include <QBuffer>
#include <QColor>
#include <QCryptographicHash>
#include <QFont>
#include <QFontMetrics>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QPainter>
#include <QPolygonF>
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
                    const auto metrics = painter.fontMetrics();
                    const auto available = plotRect.width() - 6;
                    const auto label = metrics.elidedText(
                        QString::fromStdString(marker.name), Qt::ElideRight, available);
                    const auto width = std::min(available, metrics.horizontalAdvance(label) + 2);
                    const auto labelLeft = left + 3 + width <= plotRect.right() + 1
                        ? left + 3 : std::max(plotRect.left() + 3, left - 3 - width);
                    painter.drawText(
                        QRect(
                            labelLeft,
                            kOuterMargin + kRulerHeight / 2,
                            width,
                            kRulerHeight / 2 - 2),
                        Qt::AlignLeft | Qt::AlignVCenter,
                        label);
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
        if (majorGridX.empty()) {
            const auto rangeLabel = QString::fromStdString(formatTick(range_.start, project_.timeBase))
                + QStringLiteral(" – ")
                + QString::fromStdString(formatTick(range_.end, project_.timeBase));
            const QRect bounds(plotRect.left(), kOuterMargin, plotRect.width(), kRulerHeight / 2 + 2);
            painter.setPen(theme.mutedText);
            painter.drawText(bounds, Qt::AlignCenter,
                painter.fontMetrics().elidedText(rangeLabel, Qt::ElideMiddle, bounds.width()));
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
                painter.setBrush(theme.accent);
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
    const auto svgBodyHash = QCryptographicHash::hash(artifacts.svg, QCryptographicHash::Sha256).toHex();
    artifacts.svg += detail::imageOwnerMark(artifacts.scenarioKey, pngHash, svgBodyHash) + '\n';
    result.artifacts = std::move(artifacts);
    return result;
}

bool writeArtifactBundleAtomic(
    const ArtifactBundle& artifacts,
    const QString& directory,
    const QString& baseName,
    QString* error,
    ImageOutputPaths* written)
{
    return detail::writeImagePair(artifacts, directory, baseName, error, {}, written);
}

} // namespace wave

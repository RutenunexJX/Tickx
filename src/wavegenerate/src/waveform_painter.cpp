#include "wave/waveform_painter.h"

#include <QCoreApplication>
#include <QPaintEngine>
#include <QPainter>

#include <algorithm>
#include <cmath>
#include <limits>

namespace wave {

QString busPresetDisplayLabel(const std::string_view presetId)
{
    if (presetId == "zero") return QStringLiteral("0");
    if (presetId == "reserved") return QStringLiteral("RESERVED");
    if (presetId == "dont-care") return QStringLiteral("DON'T CARE");
    if (presetId == "x") return QStringLiteral("X");
    if (presetId == "z") return QStringLiteral("Z");
    return QStringLiteral("BUS VALUE");
}

QString displayLaneValue(const Lane& lane, const std::string_view value)
{
    const auto label = lane.kind == LaneKind::Bus ? busTextLabel(value) : std::nullopt;
    const auto text = label.value_or(value);
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

std::string busPresetId(const Segment& segment)
{
    const auto preset = segment.extensions.find(std::string(kBusPresetExtension));
    if (preset == segment.extensions.end()) return {};
    auto value = preset->second;
    if (value.size() >= 2 && value.front() == '"' && value.back() == '"') {
        value = value.substr(1, value.size() - 2);
    }
    return value;
}


WaveformGrid waveformGrid(const ClockDomain* clock, Tick visibleStart, Tick major, double pixelsPerTick)
{
    auto minor = std::max<Tick>(1, major / 5);
    Tick anchor = 0;
    if (clock) {
        // Coarsen by whole cycles at low zoom; never introduce off-clock grid lines.
        const auto multipleForPixels = [pixelsPerTick](const Tick unit, const double pixels) {
            const auto maximum = std::numeric_limits<Tick>::max() / unit;
            const auto desired = std::ceil(pixels / (static_cast<double>(unit) * pixelsPerTick));
            return unit * (desired >= static_cast<double>(maximum)
                ? maximum : std::max<Tick>(1, static_cast<Tick>(desired)));
        };
        minor = multipleForPixels(clock->period, 8.0);
        major = multipleForPixels(minor, 110.0);
        anchor = tickAtCycle(*clock, 0, clock->activeEdge).value_or(clock->phase)
            % clock->period;
        if (anchor < 0) anchor += clock->period;
    }
    auto first = visibleStart - (visibleStart - anchor) % minor;
    if (first > visibleStart) first -= minor;

    return {major, minor, anchor, first};
}

void paintWaveRuling(QPainter& painter, const QRect& waveformRect,
                     const SignalBackgroundStyle& background, const std::vector<int>& majorGridX)
{
    const auto ruling = background.ruling;
    if (ruling == SignalBackgroundStyle::Ruling::None) return;
    const auto& theme = background.theme;
    const auto centerY = waveformRect.top() + waveformRect.height() / 2;
    painter.save();
    painter.setClipRect(waveformRect.adjusted(0, 1, 0, -1));
    painter.setPen(QPen(theme.gridMinor, 1, ruling == SignalBackgroundStyle::Ruling::Ruled
        ? Qt::DotLine : Qt::SolidLine));
    if (ruling != SignalBackgroundStyle::Ruling::Crosses) {
        painter.drawLine(waveformRect.left(), centerY, waveformRect.right(), centerY);
        if (ruling == SignalBackgroundStyle::Ruling::Graph) {
            painter.drawLine(waveformRect.left(), waveformRect.top()+waveformRect.height()/4, waveformRect.right(), waveformRect.top()+waveformRect.height()/4);
            painter.drawLine(waveformRect.left(), waveformRect.top()+3*waveformRect.height()/4, waveformRect.right(), waveformRect.top()+3*waveformRect.height()/4);
        }
    } else {
        for (const auto x : majorGridX) {
            painter.drawLine(x-3, centerY, x+3, centerY);
            painter.drawLine(x, centerY-3, x, centerY+3);
        }
    }
    painter.restore();
}

void paintBusStateIcon(QPainter& painter, bool reserved, const QRect& rect, const QColor& color)
{
    if (rect.isEmpty()) return;
    const qreal side = std::min(rect.width(), rect.height());
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    painter.translate(rect.x() + (rect.width()-side)/2, rect.y() + (rect.height()-side)/2);
    painter.scale(side/24, side/24);
    painter.setPen(QPen(color, 1.75, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter.setBrush(Qt::NoBrush);
    QPainterPath path;
    if (reserved) {
        painter.drawRoundedRect(QRectF(5, 10, 14, 11), 1.8, 1.8);
        path.moveTo(8, 10); path.lineTo(8, 7); path.cubicTo(8, 1, 16, 1, 16, 7); path.lineTo(16, 10);
        painter.drawLine(QPointF(12,14), QPointF(12,17));
    } else {
        path.moveTo(2, 12); path.cubicTo(7, 3, 17, 3, 22, 12); path.cubicTo(17, 21, 7, 21, 2, 12);
        painter.drawEllipse(QPointF(12, 12), 3, 3);
        painter.drawLine(QPointF(3,3), QPointF(21,21));
    }
    painter.drawPath(path);
    painter.restore();
}

void WaveformPainter::drawLane(QPainter& painter, const Lane& lane, const QRect& rect,
                               Tick start, Tick end, bool preview) const
{
    switch (lane.kind) {
    case LaneKind::Clock: drawClock(painter, lane, rect, start, end, preview); break;
    case LaneKind::Bit: drawBitSegments(painter, lane, rect, start, end, preview); break;
    case LaneKind::Group: break;
    default: drawBusSegments(painter, lane, rect, start, end, preview); break;
    }
}

// QSvgGenerator does not emit the painter's clip rectangle. Clock paths are
// open polylines ordered by x, including vertical edges and sloped ramps.
static QPainterPath visibleClockPath(const QPainterPath& path, const QRect& rect)
{
    const auto left = rect.left();
    const auto right = rect.left() + rect.width();
    QPainterPath result;
    for (int i = 1; i < path.elementCount(); ++i) {
        const QPointF a = path.elementAt(i - 1);
        const QPointF b = path.elementAt(i);
        if (b.x() < left) continue;
        if (a.x() > right) break;
        const auto crossing = [&](qreal x) {
            return QPointF(x, a.y() + (b.y() - a.y()) * (x - a.x()) / (b.x() - a.x()));
        };
        if (result.isEmpty()) result.moveTo(a.x() < left ? crossing(left) : a);
        if (b.x() > right) {
            result.lineTo(crossing(right));
            break;
        }
        result.lineTo(b);
    }
    return result;
}

void WaveformPainter::drawClock(
    QPainter& painter,
    const Lane& lane,
    const QRect& rect,
    const Tick visibleStart,
    const Tick visibleEnd,
    const bool preview) const
{
    const auto* clock = project ? findClock(*project, lane.clockDomainId) : nullptr;
    if (!clock || !clock->isValid()) {
        painter.setPen(theme.error);
        painter.drawText(rect.adjusted(12, 0, -8, 0), Qt::AlignVCenter,
                         QCoreApplication::translate("wave::WaveCanvas", "Unresolved clock domain"));
        return;
    }

    const auto highY = rect.top() + 12;
    const auto lowY = rect.bottom() - 12;
    const auto style = appearance::signal(project, lane, scheme);
    QPen pen = style.pen(preview);
    painter.setRenderHint(QPainter::Antialiasing, !style.pixel);
    painter.setPen(pen);

    const auto drawOverrides = [&] {
        auto iterator = std::lower_bound(
            lane.segments.begin(),
            lane.segments.end(),
            visibleStart,
            [](const Segment& segment, const Tick tick) {
                return segment.end <= tick;
            });
        for (; iterator != lane.segments.end() && iterator->start < visibleEnd; ++iterator) {
            const auto mode = clockOverrideModeFromString(iterator->value);
            if (!mode) continue;
            const auto left = xAtTick(std::max(iterator->start, visibleStart));
            const auto right = xAtTick(std::min(iterator->end, visibleEnd));
            if (right <= left) continue;
            const auto gated = *mode == ClockOverrideMode::Gated;
            painter.fillRect(
                QRect(left, rect.top() + 1, std::max(1, right - left), rect.height() - 2),
                gated ? theme.warningSurface : theme.errorSurface);
            painter.setPen(QPen(
                gated ? theme.warning : theme.error,
                2.0,
                preview || !gated ? Qt::DashLine : Qt::SolidLine));
            const auto y = gated ? lowY : (highY + lowY) / 2;
            painter.drawLine(left, y, right, y);
            painter.setPen(gated ? theme.warning : theme.error);
            const auto fullLabel = gated ? QCoreApplication::translate("wave::WaveCanvas", "GATED")
                                         : QCoreApplication::translate("wave::WaveCanvas", "DISABLED · X");
            const auto compactLabel = gated ? QCoreApplication::translate("wave::WaveCanvas", "G")
                                            : QCoreApplication::translate("wave::WaveCanvas", "X");
            const auto availableWidth = right - left - 8;
            const auto label = painter.fontMetrics().horizontalAdvance(fullLabel)
                    <= availableWidth
                ? fullLabel
                : compactLabel;
            if (painter.fontMetrics().horizontalAdvance(label) <= availableWidth) {
                painter.drawText(
                    QRect(left + 4, rect.top(), right - left - 8, rect.height()),
                    Qt::AlignCenter,
                    label);
            }
            painter.setPen(QPen(
                gated ? theme.warning : theme.error,
                1.0,
                Qt::DashLine));
            painter.drawLine(left, rect.top() + 2, left, rect.bottom() - 2);
            painter.drawLine(right, rect.top() + 2, right, rect.bottom() - 2);
        }
    };

    if (static_cast<double>(clock->period) * pixelsPerTick < 2.0) {
        auto fill = style.color;
        fill.setAlpha(45);
        const QRect activity(rect.left(), highY, rect.width(), lowY - highY);
        painter.fillRect(activity, fill);
        painter.setPen(QPen(style.color, 1));
        painter.drawRect(activity);
        auto hatch = style.color;
        hatch.setAlpha(100);
        painter.fillRect(activity, QBrush(hatch, Qt::Dense4Pattern));
        painter.setPen(theme.mutedText);
        const auto label = QCoreApplication::translate("wave::WaveCanvas", "Clock · %1 · zoom in for edges")
            .arg(QString::fromStdString(formatTick(clock->period, project->timeBase)));
        const auto labelRect = painter.fontMetrics().boundingRect(label).adjusted(-5, -2, 5, 2);
        auto background = labelRect;
        background.moveCenter(QPoint(rect.left() + 8 + background.width() / 2, rect.center().y()));
        painter.fillRect(background, theme.canvas);
        painter.drawText(background, Qt::AlignCenter, label);
        drawOverrides();
        return;
    }

    auto cycle = (visibleStart - clock->phase) / clock->period - 1;
    if (visibleStart < clock->phase && (visibleStart - clock->phase) % clock->period != 0) --cycle;
    QPainterPath path;
    bool started = false;
    for (std::size_t count = 0; count < 100'000; ++count, ++cycle) {
        const auto rising = tickAtCycle(*clock, cycle, ClockEdge::Rising);
        const auto falling = tickAtCycle(*clock, cycle, ClockEdge::Falling);
        const auto nextRising = tickAtCycle(*clock, cycle + 1, ClockEdge::Rising);
        if (!rising || !falling || !nextRising) break;
        if (*rising > visibleEnd) break;
        if (*nextRising < visibleStart) continue;
        const auto risingX = xAtTick(*rising);
        const auto fallingX = xAtTick(*falling);
        const auto nextX = xAtTick(*nextRising);
        const auto ramp = style.trapezoid
            ? std::max(0.0, std::min({style.ramp, (fallingX-risingX)*.22, (nextX-fallingX)*.22}))
            : 0.0;
        if (!started) {
            path.moveTo(risingX-ramp, lowY);
            started = true;
        }
        path.lineTo(risingX+ramp, highY);
        path.lineTo(fallingX-ramp, highY);
        path.lineTo(fallingX+ramp, lowY);
        path.lineTo(nextX-ramp, lowY);
    }
    if (painter.paintEngine()->type() == QPaintEngine::SVG) {
        path = visibleClockPath(path, rect);
    }
    if (style.halo) {
        auto glow = style.color;
        glow.setAlpha(32);
        painter.strokePath(path, QPen(glow, style.stroke + 3, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    }
    painter.strokePath(path, pen);
    drawOverrides();
}

void WaveformPainter::drawBitSegments(
    QPainter& painter,
    const Lane& lane,
    const QRect& rect,
    const Tick visibleStart,
    const Tick visibleEnd,
    const bool preview) const
{
    const auto highY = rect.top() + 12;
    const auto lowY = rect.bottom() - 12;
    const auto style = appearance::signal(project, lane, scheme);
    painter.setRenderHint(QPainter::Antialiasing, !style.pixel);
    struct Interval { Tick start, end; char value; };
    std::vector<Interval> intervals;
    const auto drawInterval = [&](Tick start, Tick end, char value) {
        if (end <= start) return;
        value = value == 'x' ? 'X' : value == 'z' ? 'Z' : value;
        if (!intervals.empty() && intervals.back().end == start && intervals.back().value == value)
            intervals.back().end = end;
        else intervals.push_back({start,end,value});
    };

    auto iterator = std::lower_bound(
        lane.segments.begin(),
        lane.segments.end(),
        visibleStart,
        [](const Segment& segment, const Tick tick) { return segment.end <= tick; });
    auto cursor = visibleStart;
    for (; iterator != lane.segments.end() && iterator->start < visibleEnd; ++iterator) {
        const auto segmentStart = std::max(iterator->start, visibleStart);
        const auto segmentEnd = std::min(iterator->end, visibleEnd);
        if (segmentStart > cursor) drawInterval(cursor, segmentStart, '0');
        if (segmentEnd > segmentStart) {
            drawInterval(
                segmentStart,
                segmentEnd,
                iterator->value.empty() ? 'X' : iterator->value.front());
            cursor = std::max(cursor, segmentEnd);
        }
    }
    if (cursor < visibleEnd) drawInterval(cursor, visibleEnd, '0');
    const auto binary = [](char value) { return value == '0' || value == '1'; };
    const auto rampAt = [&](std::size_t index) {
        if (!style.trapezoid || index == 0 || index >= intervals.size()
            || !binary(intervals[index-1].value) || !binary(intervals[index].value)) return 0.0;
        const auto before = double(xAtTick(intervals[index-1].end) - xAtTick(intervals[index-1].start));
        const auto after = double(xAtTick(intervals[index].end) - xAtTick(intervals[index].start));
        return std::max(0.0, std::min({style.ramp, before*.22, after*.22}));
    };
    for (std::size_t i=0; i<intervals.size(); ++i) {
        const auto& interval = intervals[i];
        const auto left = xAtTick(interval.start), right = xAtTick(interval.end);
        if (right <= left) continue;
        if (!binary(interval.value)) {
            painter.fillRect(QRect(left, highY, right-left, lowY-highY), style.fill);
            painter.setPen(QPen(interval.value == 'Z' ? theme.accent : theme.error, 1.25, Qt::DashLine));
            painter.drawLine(left, (highY+lowY)/2, right, (highY+lowY)/2);
            if (right-left > 20) painter.drawText(QRect(left,highY,right-left,lowY-highY), Qt::AlignCenter, QString(QChar::fromLatin1(interval.value)));
            continue;
        }
        const auto y = interval.value == '1' ? highY : lowY;
        const auto ramp = rampAt(i);
        QPainterPath path;
        if (i > 0 && binary(intervals[i-1].value) && intervals[i-1].value != interval.value) {
            path.moveTo(left-ramp, intervals[i-1].value == '1' ? highY : lowY);
            path.lineTo(left+ramp, y);
        } else path.moveTo(left, y);
        path.lineTo(right-rampAt(i+1), y);
        if (style.halo) {
            auto glow = style.color; glow.setAlpha(32);
            painter.strokePath(path, QPen(glow, style.stroke+3, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        }
        painter.strokePath(path, style.pen(preview));
    }
}

void WaveformPainter::drawBusSegments(
    QPainter& painter,
    const Lane& lane,
    const QRect& rect,
    const Tick visibleStart,
    const Tick visibleEnd,
    const bool preview) const
{
    const auto top = rect.top() + 10;
    const auto bottom = rect.bottom() - 10;
    const auto middle = (top + bottom) / 2;
    const auto style = appearance::signal(project, lane, scheme);
    const auto ink = appearance::theme(style.fill.lightness()<128 ? WaveformColorScheme::Dark : WaveformColorScheme::Light).text;
    painter.setRenderHint(QPainter::Antialiasing, !style.pixel);
    const auto drawUndefined = [this, &painter, &style, ink, top, bottom, middle](
                                   const Tick start,
                                   const Tick end,
                                   const QString& label,
                                   const bool highImpedance = false) {
        if (end <= start) return;
        const auto left = xAtTick(start);
        const auto right = xAtTick(end);
        if (right <= left) return;
        const auto color = highImpedance ? theme.accent : theme.error;
        painter.fillRect(QRect(left, top, std::max(1, right - left), bottom - top), style.fill);
        painter.setPen(QPen(color, 1.5, Qt::DashLine));
        painter.drawLine(left, middle, right, middle);
        painter.setPen(QPen(color, 1.0, Qt::DashLine));
        painter.drawLine(left, top, left, bottom);
        painter.drawLine(right, top, right, bottom);
        if (right - left > 24) {
            painter.setPen(ink);
            painter.drawText(
                QRect(left + 4, top, right - left - 8, bottom - top),
                Qt::AlignCenter,
                label);
        }
    };
    const auto drawSpecial = [this, &painter, &style, ink, top, bottom, middle, preview](
                                  const Tick start,
                                  const Tick end, const bool reserved) {
        if (end <= start) return;
        const auto left = xAtTick(start);
        const auto right = xAtTick(end);
        if (right <= left) return;
        const auto cut = std::min(6, (right-left)/4);
        QPainterPath path;
        if (reserved) {
            path.moveTo(left, top+5); path.lineTo(left+cut, top+5); path.lineTo(left+cut, top);
            path.lineTo(right-cut, top); path.lineTo(right-cut, top+5); path.lineTo(right, top+5);
            path.lineTo(right, bottom-5); path.lineTo(right-cut, bottom-5); path.lineTo(right-cut, bottom);
            path.lineTo(left+cut, bottom); path.lineTo(left+cut, bottom-5); path.lineTo(left, bottom-5);
        } else {
            path.moveTo(left,middle); path.lineTo(left+cut,top); path.lineTo(right-cut,top);
            path.lineTo(right,middle); path.lineTo(right-cut,bottom); path.lineTo(left+cut,bottom);
        }
        path.closeSubpath();
        painter.fillPath(path, style.fill);
        if (reserved) {
            auto hatch = style.color; hatch.setAlpha(70);
            painter.fillPath(path, QBrush(hatch, Qt::BDiagPattern));
        }
        auto pen = style.pen(preview);
        if (!reserved) pen.setStyle(Qt::DashLine);
        painter.strokePath(path, pen);
        if (reserved && right-left > 24) {
            painter.setPen(QPen(style.color, 1));
            painter.drawLine(left+10, top+1, left+10, bottom-1);
            painter.drawLine(right-10, top+1, right-10, bottom-1);
        }
        if (right-left > 30) {
            const QRect symbol((left+right)/2-9,middle-9,18,18);
            painter.fillRect(symbol.adjusted(-2,-2,2,2),style.fill);
            paintBusStateIcon(painter, reserved, symbol, ink);
        }
    };

    const auto implicitUndefined = lane.kind == LaneKind::Bus;
    auto iterator = std::lower_bound(
        lane.segments.begin(),
        lane.segments.end(),
        visibleStart,
        [](const Segment& segment, const Tick tick) { return segment.end <= tick; });
    auto cursor = visibleStart;
    for (; iterator != lane.segments.end() && iterator->start < visibleEnd; ++iterator) {
        const auto segmentStart = std::max(iterator->start, visibleStart);
        const auto segmentEnd = std::min(iterator->end, visibleEnd);
        if (implicitUndefined && segmentStart > cursor) {
            drawUndefined(cursor, segmentStart, QStringLiteral("X"));
        }
        if (segmentEnd <= segmentStart) continue;

        const auto bits = implicitUndefined
            ? laneValueBits(lane, iterator->value)
            : std::optional<std::string>{};
        const auto allX = bits && !bits->empty()
            && std::all_of(bits->begin(), bits->end(), [](const char bit) { return bit == 'X'; });
        const auto allZ = bits && !bits->empty()
            && std::all_of(bits->begin(), bits->end(), [](const char bit) { return bit == 'Z'; });
        const auto preset = busPresetId(*iterator);
        const auto presetLabel = preset.empty()
            ? QString{}
            : busPresetDisplayLabel(preset);
        if (preset == "dont-care" || preset == "reserved") {
            drawSpecial(segmentStart, segmentEnd, preset == "reserved");
            cursor = std::max(cursor, segmentEnd);
            continue;
        }
        if (allX || allZ) {
            drawUndefined(
                segmentStart,
                segmentEnd,
                presetLabel.isEmpty()
                    ? (allZ ? QStringLiteral("Z") : QStringLiteral("X"))
                    : presetLabel,
                allZ);
            cursor = std::max(cursor, segmentEnd);
            continue;
        }

        const auto left = xAtTick(segmentStart);
        const auto right = xAtTick(segmentEnd);
        const auto bevel = std::min(style.bevel, std::max(0.0, (right - left) / 3.0));
        const auto path = style.valuePath(QRectF(left, top, right-left, bottom-top));
        painter.fillPath(path, style.fill);
        painter.setPen(style.pen(preview));
        painter.strokePath(path, painter.pen());
        if (style.doubleOutline) {
            painter.setPen(QPen(style.color,.7));
            painter.drawLine(QPointF(left+bevel+2,top+4),QPointF(right-bevel-2,top+4));
            painter.drawLine(QPointF(left+bevel+2,bottom-4),QPointF(right-bevel-2,bottom-4));
        }
        if (style.facets) {
            painter.setPen(QPen(style.color,.8));
            painter.drawLine(QPointF(left+bevel,top),QPointF(left+bevel,bottom));
            painter.drawLine(QPointF(right-bevel,top),QPointF(right-bevel,bottom));
        }
        if (right - left > 28) {
            painter.setPen(ink);
            const QRect labelRect(left + bevel + 4, top, right - left - 2 * bevel - 8, bottom - top);
            auto label = presetLabel.isEmpty() ? displayLaneValue(lane, iterator->value) : presetLabel;
            if (painter.paintEngine()->type() == QPaintEngine::SVG) {
                label = painter.fontMetrics().elidedText(label, Qt::ElideRight, labelRect.width());
                if (label == QStringLiteral("…") || label == QStringLiteral("...")) label.clear();
            }
            if (!label.isEmpty()) painter.drawText(labelRect, Qt::AlignCenter, label);
        }
        cursor = std::max(cursor, segmentEnd);
    }
    if (implicitUndefined && cursor < visibleEnd) {
        drawUndefined(cursor, visibleEnd, QStringLiteral("X"));
    }
}

} // namespace wave
